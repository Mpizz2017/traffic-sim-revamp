#!/usr/bin/env python3
"""Match the ramps in roads.json to CTDOT count stations and write traffic.json.

    python3 src/main/util/traffic/fetch_counts.py

CTDOT counts cars on nearly every ramp for a day or two every few years, hour by
hour. Each ramp gets 24 numbers: cars per hour on an average weekday, starting at
midnight. Run it again when ramps are added or CTDOT publishes new counts.
"""
import concurrent.futures
import html
import json
import math
import pathlib
import re
import tempfile
import urllib.parse
import urllib.request

LAYER = ("https://services1.arcgis.com/FCaUeJ5SOVtImake/arcgis/rest/services/"
         "CTDOT_Traffic_Monitoring_Data/FeatureServer/0/query")
CPP = pathlib.Path(__file__).resolve().parents[2] / "cpp"
CACHE = pathlib.Path(tempfile.gettempdir()) / "ctdot-counts"
MAX_DISTANCE = 400      # metres between a ramp and its station
WEEKDAYS = {"Mon", "Tue", "Wed", "Thu", "Fri"}

# Ramps CTDOT doesn't count, and a station to borrow numbers from. Both of these
# are the New Canaan rest area; GREE-589 is the northbound rest area in Greenwich.
STAND_INS = {"offr_10": "GREE-589", "onr_11": "GREE-589"}


def stations(route, nodes):
    pad = 0.02
    lats, lons = [n["lat"] for n in nodes], [n["lon"] for n in nodes]
    query = {"where": f"StateRoute={int(route)} AND Latitude>{min(lats) - pad} AND Latitude<{max(lats) + pad}"
                      f" AND Longitude>{min(lons) - pad} AND Longitude<{max(lons) + pad}",
             "outFields": "StationID,Latitude,Longitude,HourlyCountLink", "returnGeometry": "false", "f": "json"}
    with urllib.request.urlopen(LAYER, data=urllib.parse.urlencode(query).encode(), timeout=30) as reply:
        return [f["attributes"] for f in json.load(reply)["features"]]


def page(station):
    """The station's report as plain text. Kept on disk, since the site is slow."""
    CACHE.mkdir(exist_ok=True)
    file = CACHE / f'{station["StationID"]}.html'
    if not file.exists():
        for attempt in range(3):
            try:
                with urllib.request.urlopen(station["HourlyCountLink"], timeout=20) as reply:
                    file.write_bytes(reply.read())
                break
            except OSError:
                if attempt == 2:
                    raise
    return to_text(file.read_text(encoding="utf-8", errors="replace"))


def to_text(text):
    text = re.sub(r"<style.*?</style>|<script.*?</script>", "", text, flags=re.S)
    return html.unescape(re.sub(r"<[^>]+>", "", text))


def one_way(station, direction):
    """Counts for one direction at a station that covers both, or None."""
    site = station["HourlyCountLink"].rsplit("/", 1)[0] + "/"
    with urllib.request.urlopen(station["HourlyCountLink"], timeout=25) as reply:
        front = reply.read().decode("utf-8", "replace")
    link = re.search(rf"assign\('(drilldown[^']+)'\)\">{direction}<", front, re.I)
    if not link:
        return None
    with urllib.request.urlopen(site + link[1], timeout=25) as reply:
        return hourly(to_text(reply.read().decode("utf-8", "replace")))


def hourly(report):
    """Average weekday count for each hour, or None if hours are missing."""
    lines = report.splitlines()
    head = next((i for i, l in enumerate(lines) if re.fullmatch(r"(\s+(Mon|Tue|Wed|Thu|Fri|Sat|Sun))+\s*", l)), None)
    if head is None:
        return None
    # Columns are found by position, because partial days leave blanks.
    days = [(m.end(), m.group()) for m in re.finditer(r"\w{3}", lines[head])]
    hours = [[] for _ in range(24)]
    for line in lines[head + 1:]:
        when = re.match(r"\s*(\d\d):00(am|pm)", line)
        if not when:
            if line.startswith("Totals"):
                break
            continue
        hour = int(when[1]) % 12 + (12 if when[2] == "pm" else 0)
        for m in re.finditer(r"\d+", line[when.end():]):
            end = m.end() + when.end()
            day = min(days, key=lambda d: abs(d[0] - end))[1]
            if day in WEEKDAYS:
                hours[hour].append(int(m.group()))
    return [round(sum(h) / len(h)) for h in hours] if all(hours) else None


def distance(ramp, station):
    k = math.cos(math.radians(station["Latitude"])) * 111320
    pts = [((n["lon"] - station["Longitude"]) * k, (n["lat"] - station["Latitude"]) * 110540) for n in ramp["nodes"]]
    best = math.inf
    for (ax, ay), (bx, by) in zip(pts, pts[1:]):
        dx, dy = bx - ax, by - ay
        t = max(0, min(1, -(ax * dx + ay * dy) / ((dx * dx + dy * dy) or 1)))
        best = min(best, math.hypot(ax + t * dx, ay + t * dy))
    return best


def main():
    roads = json.loads((CPP / "roads.json").read_text())
    highways = [s for s in roads["segments"] if s["type"] == "highway"]
    name, direction = highways[0]["name"], highways[0]["direction"]
    found = stations(re.search(r"\d+", name)[0], [n for s in highways for n in s["nodes"]])
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        pages = dict(zip((s["StationID"] for s in found), pool.map(page, found)))

    side = direction[0].upper() + "B"          # "NB"
    options = []
    for s in found:
        text = pages[s["StationID"]]
        s["about"] = (re.search(rf"^\s*Route\s+\d+\s*-?\s*(?:[\d.]+ mi)?\s*(.*)$", text, re.M) or ["", ""])[1].strip()
        year = re.search(r"Start Report\.+\s*\d+-\w+-(\d+)", text)
        s["year"] = int(year[1]) if year else 0
        s["cars"] = hourly(text)
        kind = re.match(rf"{side} (On|Off) Ramp", s["about"])
        if kind and s["cars"]:
            options.append((s, kind[1].lower() + "ramp"))

    # Closest pairs first, each station used once. Newer counts win when two share a spot.
    pairs = sorted(((round(distance(r, s) / 25), -s["year"], r["id"], s["StationID"], r, s)
                    for s, kind in options for r in roads["segments"] if r["type"] == kind), key=lambda p: p[:4])
    ramps, used = {}, set()
    for near, _, rid, sid, ramp, s in pairs:
        if rid in ramps or sid in used or near * 25 > MAX_DISTANCE:
            continue
        used.add(sid)
        ramps[rid] = {"station": sid, "about": s["about"], "year": s["year"], "hourly": s["cars"]}
        ramps[rid]["_far"] = round(distance(ramp, s))

    by_id = {s["StationID"]: s for s in found}
    for rid, sid in STAND_INS.items():
        if rid not in ramps and sid in by_id and any(r["id"] == rid for r in roads["segments"]):
            s = by_id[sid]
            ramps[rid] = {"station": sid, "about": "estimate, from " + s["about"], "year": s["year"],
                          "hourly": s["cars"], "_far": 0}

    for r in roads["segments"]:
        if "ramp" in r["type"]:
            m = ramps.get(r["id"])
            print(f'{r["id"]:8} #{r["number"]!s:4}', f'{m["_far"]:4} m  {m["station"]}  {m["year"]}  '
                  f'{sum(m["hourly"]):6}/day  {m["about"]}' if m else "NO STATION")
    for m in ramps.values():
        del m["_far"]

    start, entering = entering_traffic(highways, roads, found, ramps, direction)
    print(f'entering at the start: {sum(entering)}/day, from {start["StationID"]} {start["about"]}')
    (CPP / "traffic.json").write_text(json.dumps({
        "highways": [{"name": name, "direction": direction, "station": start["StationID"], "hourly": entering}],
        "ramps": ramps}, indent=1) + "\n")


def entering_traffic(highways, roads, found, ramps, direction):
    """Cars per hour where the highway begins: the first two-way station, less the ramps before it."""
    ends = {s["nodes"][-1]["id"] for s in highways}
    begin = next(s for s in highways if s["nodes"][0]["id"] not in ends)["nodes"][0]
    k = math.cos(math.radians(begin["lat"])) * 111320
    away = lambda lat, lon: math.hypot((lon - begin["lon"]) * k, (lat - begin["lat"]) * 110540)
    for s in sorted(found, key=lambda s: away(s["Latitude"], s["Longitude"])):
        if "Ramp" in s["about"] and "Area" not in s["about"]:
            continue
        cars = one_way(s, direction)
        if not cars:
            continue
        for r in roads["segments"]:
            if r["id"] not in ramps:
                continue
            meets = r["nodes"][0] if r["type"] == "offramp" else r["nodes"][-1]
            if away(meets["lat"], meets["lon"]) < away(s["Latitude"], s["Longitude"]):
                sign = 1 if r["type"] == "offramp" else -1
                cars = [max(0, c + sign * x) for c, x in zip(cars, ramps[r["id"]]["hourly"])]
        return s, cars
    raise SystemExit("no station counts this direction of the highway")


if __name__ == "__main__":
    main()
