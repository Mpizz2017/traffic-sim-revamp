// ═══════════════════════════════════════════════════════════════
// Road Editor — v3
//
// Emits geometry, connectivity and hand-entered attributes.
// All assembly (stitching highways, attaching ramps) is the parser's job.
//
// Handlers are top-level function declarations because index.html wires
// buttons with onclick="..." attributes. Do not wrap this file in a module
// or an IIFE without also switching to addEventListener.
// ═══════════════════════════════════════════════════════════════

const TYPE_COLOR = { highway: '#4a9eff', ramp: '#3ddc84', merge: '#ffc857' };
const LANE_DEFAULT = { highway: 2, ramp: 1, merge: 1 };
const LANE_WIDTH_M = 3.7;

const NODE_COLOR = {
  junction:      '#7b61ff',  // has a ref, or something refs it
  danglingBad:   '#ff6b6b',  // unconnected end, no boundary set
  danglingOk:    '#3ddc84',  // unconnected end, boundary set
};

const state = {
  // draw defaults
  type: 'highway',
  lanes: 2,
  route: '',
  direction: 'N',

  segments: [],
  current: null,
  selected: null,
  nextSegId: 1,

  refLat: null,
  refLng: null,

  panX: 0, panY: 0, zoom: 0.05,
  isPanning: false, panStart: null,
};

// ─── MAP ───────────────────────────────────────────────────────
const map = L.map('map', { zoomControl: true, doubleClickZoom: false })
             .setView([41.14, -73.38], 13);

L.tileLayer(
  'https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}',
  { attribution: 'Esri World Imagery', maxZoom: 19 }
).addTo(map);

let mapLayers = [];          // [{ id, line, markers: [] }]
let currentLine = null;      // in-progress polyline
let currentMarkers = [];

// ─── SEGMENT / NODE HELPERS ────────────────────────────────────

function makeSegment(type) {
  const seg = {
    id: state.nextSegId++,
    type,
    lanes: state.lanes,
    nodes: [],
    nextNodeId: 0,
    closed: false,
  };
  if (type === 'highway') {
    seg.route = state.route;
    seg.direction = state.direction;
  } else if (type === 'ramp') {
    seg.ramp = { number: '', kind: 'on' };
  }
  return seg;
}

// Stable IDs: the counter only ever increases. Splicing a node into the
// middle does NOT renumber anything after it, which is what keeps refs
// pointing at the node they were written for.
function addNode(seg, lat, lng, ref, insertAt) {
  const node = {
    id: seg.nextNodeId++,
    lat, lng,
    ref: ref || null,
    boundary: null,
    role: null,
  };
  if (insertAt == null) seg.nodes.push(node);
  else                  seg.nodes.splice(insertAt, 0, node);
  return node;
}

function findSeg(id) {
  if (state.current && state.current.id === id) return state.current;
  return state.segments.find(s => s.id === id) || null;
}

function findNode(segId, nodeId) {
  const seg = findSeg(segId);
  if (!seg) return null;
  return seg.nodes.find(n => n.id === nodeId) || null;
}

function allSegments() {
  return state.current ? [...state.segments, state.current] : state.segments;
}

// Is anything pointing at this node?
function isReferenced(segId, nodeId) {
  for (const seg of allSegments()) {
    for (const n of seg.nodes) {
      if (n.ref && n.ref.segment === segId && n.ref.node === nodeId) return true;
    }
  }
  return false;
}

// Follow refs back to the original node. Several segments can each ref the
// same highway node, so two nodes are the same point when their roots match
// — comparing refs directly would miss that.
function nodeRoot(seg, node) {
  let segId = seg.id, nodeId = node.id, cur = node;
  for (let hops = 0; hops < 16 && cur && cur.ref; hops++) {
    const next = findNode(cur.ref.segment, cur.ref.node);
    if (!next) break;
    segId = cur.ref.segment;
    nodeId = cur.ref.node;
    cur = next;
  }
  return `${segId}:${nodeId}`;
}

// root key → Set of segment ids meeting there. Rebuilt per draw; one pass.
let sharing = new Map();

function buildSharing() {
  sharing = new Map();
  for (const seg of allSegments()) {
    for (const node of seg.nodes) {
      const r = nodeRoot(seg, node);
      if (!sharing.has(r)) sharing.set(r, new Set());
      sharing.get(r).add(seg.id);
    }
  }
}

// Node-index pairs. A closed ring adds the wrap edge; that edge is implied
// rather than stored, so there's no duplicate node and no self-ref.
function edgesOf(seg) {
  const out = [];
  for (let i = 0; i + 1 < seg.nodes.length; i++) out.push([i, i + 1]);
  if (seg.closed && seg.nodes.length > 2) out.push([seg.nodes.length - 1, 0]);
  return out;
}

// Edges of `seg` whose BOTH endpoints are shared with segment `otherId`.
// One shared node is a touch; two adjacent shared nodes is a shared edge.
function sharedEdges(seg, otherId) {
  const out = [];
  for (const [a, b] of edgesOf(seg)) {
    if (segmentsAtNode(seg, seg.nodes[a]).includes(otherId) &&
        segmentsAtNode(seg, seg.nodes[b]).includes(otherId)) {
      out.push([a, b]);
    }
  }
  return out;
}

function segmentsAtNode(seg, node) {
  const ids = sharing.get(nodeRoot(seg, node));
  return ids ? [...ids] : [seg.id];
}

// One colour per distinct segment type meeting at this node. A node shared
// by a highway and a merge comes back blue + amber, drawn as a split disc.
function nodeColors(seg, node) {
  if (isDangling(seg, node)) {
    return [node.boundary ? NODE_COLOR.danglingOk : NODE_COLOR.danglingBad];
  }
  const cols = segmentsAtNode(seg, node)
    .map(id => { const s = findSeg(id); return s ? TYPE_COLOR[s.type] : null; })
    .filter(Boolean);
  const uniq = [...new Set(cols)];
  return uniq.length ? uniq : [TYPE_COLOR[seg.type]];
}

function isJunction(seg, node) {
  return segmentsAtNode(seg, node).length > 1;
}

// Segments sharing at least one node with this one.
function neighboursOf(seg) {
  const out = new Set();
  for (const node of seg.nodes) {
    for (const id of segmentsAtNode(seg, node)) if (id !== seg.id) out.add(id);
  }
  return out;
}

// An endpoint with no ref out and no ref in — the edge of the world.
function isDangling(seg, node) {
  const idx = seg.nodes.indexOf(node);
  if (idx !== 0 && idx !== seg.nodes.length - 1) return false;
  if (node.ref) return false;
  return !isReferenced(seg.id, node.id);
}

function danglingNodes(seg) {
  return seg.nodes.filter(n => isDangling(seg, n));
}

// ─── SNAPPING ──────────────────────────────────────────────────

function findNearbyNode(latlng, pixelRadius = 12) {
  const click = map.latLngToContainerPoint(latlng);
  let best = null, bestDist = pixelRadius;

  // Every node is snappable, including nodes on the segment being drawn.
  // The one exception is the node just placed — snapping to it would make
  // a zero-length edge.
  const skip = state.current && state.current.nodes.length
    ? state.current.nodes[state.current.nodes.length - 1]
    : null;

  for (const seg of allSegments()) {
    for (const node of seg.nodes) {
      if (node === skip) continue;
      const p = map.latLngToContainerPoint(L.latLng(node.lat, node.lng));
      const d = Math.hypot(p.x - click.x, p.y - click.y);
      if (d < bestDist) { bestDist = d; best = { seg, node }; }
    }
  }
  return best;
}

// Is this click on the first node of the segment being drawn? Compared by
// position, never by node identity: once a segment starts on another
// segment's node there are two node objects at the same coordinates, and
// findNearbyNode returns whichever it likes. Position can't be ambiguous.
function isClosingClick(latlng, pixelRadius = 12) {
  if (!state.current || !state.current.nodes.length) return false;
  const first = state.current.nodes[0];
  const a = map.latLngToContainerPoint(latlng);
  const b = map.latLngToContainerPoint(L.latLng(first.lat, first.lng));
  return Math.hypot(a.x - b.x, a.y - b.y) <= pixelRadius;
}

function findNearbyEdge(latlng, pixelRadius = 10) {
  const click = map.latLngToContainerPoint(latlng);
  let best = null, bestDist = pixelRadius;

  for (const seg of state.segments) {
    for (let i = 0; i + 1 < seg.nodes.length; i++) {
      const a = map.latLngToContainerPoint(L.latLng(seg.nodes[i].lat,   seg.nodes[i].lng));
      const b = map.latLngToContainerPoint(L.latLng(seg.nodes[i+1].lat, seg.nodes[i+1].lng));
      const dx = b.x - a.x, dy = b.y - a.y;
      const lenSq = dx*dx + dy*dy;
      if (lenSq < 1) continue;

      let t = ((click.x - a.x) * dx + (click.y - a.y) * dy) / lenSq;
      t = Math.max(0.05, Math.min(0.95, t));   // endpoints belong to findNearbyNode
      const cx = a.x + t * dx, cy = a.y + t * dy;
      const dist = Math.hypot(click.x - cx, click.y - cy);

      if (dist < bestDist) {
        bestDist = dist;
        const ll = map.containerPointToLatLng(L.point(cx, cy));
        best = { seg, insertAfter: i + 1, lat: ll.lat, lng: ll.lng };
      }
    }
  }
  return best;
}

// Split an existing edge, returning the new node so we can ref it.
function splitEdge(hit) {
  const node = addNode(hit.seg, hit.lat, hit.lng, null, hit.insertAfter);
  rebuildMapLayers();
  return { seg: hit.seg, node };
}

// ─── DRAWING ───────────────────────────────────────────────────

// ─── SNAP HIGHLIGHT ────────────────────────────────────────────
// Shows what the next click will attach to, before you commit to it.

let snapRing = null;
let snapKind = null;   // 'node' | 'edge' | null

function showSnap(kind, lat, lng) {
  const color = kind === 'close' ? '#7b61ff' : (kind === 'node' ? '#ffffff' : '#ffc857');
  if (!snapRing) {
    snapRing = L.circleMarker([lat, lng], {
      radius: 11, color, weight: 3, fillColor: color, fillOpacity: 0.25,
      interactive: false,
    }).addTo(map);
  } else {
    snapRing.setLatLng([lat, lng]);
    if (snapKind !== kind) snapRing.setStyle({ color, fillColor: color });
  }
  snapKind = kind;
  map.getContainer().style.cursor = 'pointer';
}

function clearSnap() {
  if (snapRing) { map.removeLayer(snapRing); snapRing = null; }
  snapKind = null;
  map.getContainer().style.cursor = '';
}

map.on('mousemove', e => {
  document.getElementById('coords').textContent =
    `${e.latlng.lat.toFixed(6)}, ${e.latlng.lng.toFixed(6)}`;

  const nodeHit = findNearbyNode(e.latlng);
  const edgeHit = nodeHit ? null : findNearbyEdge(e.latlng);

  let tipLat = e.latlng.lat, tipLng = e.latlng.lng;
  const closes = isClosingClick(e.latlng);

  if (closes) {
    const f = state.current.nodes[0];
    showSnap('close', f.lat, f.lng);
    tipLat = f.lat; tipLng = f.lng;
  } else if (nodeHit) {
    showSnap('node', nodeHit.node.lat, nodeHit.node.lng);
    tipLat = nodeHit.node.lat; tipLng = nodeHit.node.lng;
  } else if (edgeHit) {
    showSnap('edge', edgeHit.lat, edgeHit.lng);
    tipLat = edgeHit.lat; tipLng = edgeHit.lng;
  } else {
    clearSnap();
  }

  // Rubber-band to the snap point, not the raw cursor, so the line lands
  // where the click actually will.
  if (state.current && state.current.nodes.length && currentLine) {
    const pts = state.current.nodes.map(n => [n.lat, n.lng]);
    pts.push([tipLat, tipLng]);
    currentLine.setLatLngs(pts);
  }
});

map.on('mouseout', clearSnap);

map.on('click', e => {
  const lat = e.latlng.lat, lng = e.latlng.lng;

  // Lines are non-interactive now, so selection needs its own gesture.
  if (e.originalEvent && e.originalEvent.shiftKey) {
    const hit = findNearbyNode(e.latlng, 14) || findNearbyEdge(e.latlng, 14);
    if (hit) selectSeg(hit.seg.id);
    return;
  }

  if (state.refLat === null) {
    state.refLat = lat;
    state.refLng = lng;
    syncCanvasToMap();
  }

  // First node of the segment in progress always finishes it. Checked
  // before snapping so nothing else can claim the click.
  if (isClosingClick(e.latlng)) {
    const seg = state.current;
    seg.closed = seg.nodes.length >= 3;
    flash(seg.nodes[0].lat, seg.nodes[0].lng, '#7b61ff');
    finishSegment();
    return;
  }

  // What did we land on? Node beats edge beats empty space.
  const nodeHit = findNearbyNode(e.latlng);
  const edgeHit = nodeHit ? null : findNearbyEdge(e.latlng);

  if (!state.current) {
    startSegment(lat, lng, nodeHit, edgeHit);
  } else {
    continueSegment(lat, lng, nodeHit, edgeHit);
  }
});

// A double-click fires two 'click' events first, so the second one has
// already placed a node on top of the previous. Drop it before finishing.
map.on('dblclick', () => setTimeout(() => {
  const seg = state.current;
  if (seg && seg.nodes.length >= 2) {
    const a = seg.nodes[seg.nodes.length - 1];
    const b = seg.nodes[seg.nodes.length - 2];
    const pa = map.latLngToContainerPoint(L.latLng(a.lat, a.lng));
    const pb = map.latLngToContainerPoint(L.latLng(b.lat, b.lng));
    if (Math.hypot(pa.x - pb.x, pa.y - pb.y) < 4 && !a.ref) {
      seg.nodes.pop();
      const m = currentMarkers.pop();
      if (m) map.removeLayer(m);
    }
  }
  finishSegment();
}, 10));

function startSegment(lat, lng, nodeHit, edgeHit) {
  const seg = makeSegment(state.type);
  let ref = null, useLat = lat, useLng = lng;

  if (nodeHit) {
    ref = { segment: nodeHit.seg.id, node: nodeHit.node.id };
    useLat = nodeHit.node.lat;
    useLng = nodeHit.node.lng;
  } else if (edgeHit) {
    const split = splitEdge(edgeHit);
    ref = { segment: split.seg.id, node: split.node.id };
    useLat = split.node.lat;
    useLng = split.node.lng;
  }

  addNode(seg, useLat, useLng, ref);
  state.current = seg;

  currentLine = L.polyline([[useLat, useLng], [useLat, useLng]], {
    color: TYPE_COLOR[seg.type], weight: 4, opacity: 0.85, dashArray: '6 4',
    interactive: false,
  }).addTo(map);
  addCurrentMarker(useLat, useLng, true);

  updateStatus(ref
    ? 'Anchored to an existing node · click to draw on'
    : 'Click to add nodes · click existing nodes to share them · Enter to finish');
  drawPreview();
}

function continueSegment(lat, lng, nodeHit, edgeHit) {
  const seg = state.current;

  // Hitting an existing node adds it to THIS segment with a ref and keeps
  // drawing. A merge running past a highway node needs that node in its own
  // node list — breaking the segment there would drop it. Finishing is
  // always explicit: Enter or double-click.
  if (nodeHit) {
    addNode(seg, nodeHit.node.lat, nodeHit.node.lng,
            { segment: nodeHit.seg.id, node: nodeHit.node.id });
    addCurrentMarker(nodeHit.node.lat, nodeHit.node.lng, false);
    flash(nodeHit.node.lat, nodeHit.node.lng, '#ffffff');
    syncCurrentLine();
    drawPreview();
    updateStatus(`Shared seg #${nodeHit.seg.id} node ${nodeHit.node.id} · keep clicking · Enter to finish`);
    return;
  }

  if (edgeHit) {
    const split = splitEdge(edgeHit);
    addNode(seg, split.node.lat, split.node.lng,
            { segment: split.seg.id, node: split.node.id });
    addCurrentMarker(split.node.lat, split.node.lng, false);
    flash(split.node.lat, split.node.lng, '#ffc857');
    syncCurrentLine();
    drawPreview();
    updateStatus(`Split seg #${split.seg.id} at new node ${split.node.id} · keep clicking · Enter to finish`);
    return;
  }

  addNode(seg, lat, lng);
  addCurrentMarker(lat, lng, false);
  syncCurrentLine();
  drawPreview();
}

function syncCurrentLine() {
  if (currentLine && state.current) {
    currentLine.setLatLngs(state.current.nodes.map(n => [n.lat, n.lng]));
  }
}

function addCurrentMarker(lat, lng, isFirst) {
  currentMarkers.push(L.circleMarker([lat, lng], {
    radius: isFirst ? 7 : 5,
    color: '#fff', weight: 2,
    fillColor: isFirst ? '#fff' : TYPE_COLOR[state.current ? state.current.type : state.type],
    fillOpacity: 1,
    interactive: false,
  }).addTo(map));
}

function flash(lat, lng, color) {
  const m = L.circleMarker([lat, lng], {
    radius: 14, color, weight: 3, fillColor: color, fillOpacity: 0.35,
    interactive: false,
  }).addTo(map);
  setTimeout(() => map.removeLayer(m), 450);
}

function clearCurrentLayers() {
  if (currentLine) { map.removeLayer(currentLine); currentLine = null; }
  currentMarkers.forEach(m => map.removeLayer(m));
  currentMarkers = [];
  clearSnap();
}

function cancelCurrent() {
  clearCurrentLayers();
  state.current = null;
}

function finishSegment() {
  if (!state.current) return;
  if (state.current.nodes.length < 2) {
    cancelCurrent();
    rebuildMapLayers();
    refreshAll();
    updateStatus('Segment discarded — needs at least two nodes');
    return;
  }
  const wasClosed = state.current.closed;
  const id = state.current.id;
  state.segments.push(state.current);
  state.current = null;
  clearCurrentLayers();
  rebuildMapLayers();
  refreshAll();
  updateStatus(wasClosed
    ? `Outline #${id} closed · click to start another`
    : `Segment #${id} added · click to start another`);
}

// ─── MAP LAYER REBUILD ─────────────────────────────────────────
// Full teardown on every structural change. Slower than patching, but
// it removes the whole class of bugs where markers drift out of sync
// with the node array after a split or a delete.

function rebuildMapLayers() {
  mapLayers.forEach(l => {
    if (l.line) map.removeLayer(l.line);
    (l.overlays || []).forEach(o => map.removeLayer(o));
    l.markers.forEach(m => map.removeLayer(m));
  });
  mapLayers = [];

  buildSharing();
  const sel = state.selected != null ? findSeg(state.selected) : null;
  const kin = sel ? neighboursOf(sel) : new Set();

  for (const seg of state.segments) {
    // interactive:false is load-bearing. Leaflet layers swallow clicks by
    // default, so an interactive marker eats the very click you need to
    // snap to it, and an interactive line eats the click that would split
    // it. All hit-testing is done geometrically in the map click handler.
    const latlngs = seg.nodes.map(n => [n.lat, n.lng]);
    if (seg.closed && seg.nodes.length > 2) latlngs.push([seg.nodes[0].lat, seg.nodes[0].lng]);
    const isSel = seg.id === state.selected;
    const isKin = kin.has(seg.id);

    const line = L.polyline(latlngs, {
      color: TYPE_COLOR[seg.type],
      weight: isSel ? 8 : (isKin ? 6 : 5),
      opacity: 1,
      interactive: false,
    }).addTo(map);

    // Selecting a segment paints a dashed overlay along it and along every
    // segment that shares a node with it — the alternating colour is the
    // partner's, so you can read the connection off the line itself.
    // The selected segment is dashed end to end. A neighbour is dashed only
    // along the edges it actually shares with the selection — dashing the
    // whole neighbour says "these two touch somewhere", which is the thing
    // you were already trying to find out.
    const overlays = [];
    if (isSel) {
      overlays.push(L.polyline(latlngs, {
        color: '#ffffff', weight: 4, opacity: 0.95,
        dashArray: '10 10', interactive: false,
      }).addTo(map));
    } else if (isKin) {
      for (const [a, b] of sharedEdges(seg, sel.id)) {
        overlays.push(L.polyline([
          [seg.nodes[a].lat, seg.nodes[a].lng],
          [seg.nodes[b].lat, seg.nodes[b].lng],
        ], {
          color: TYPE_COLOR[sel.type], weight: 5, opacity: 1,
          dashArray: '8 8', interactive: false,
        }).addTo(map));
      }
    }

    const markers = seg.nodes.map(node => {
      const cols = nodeColors(seg, node);
      const d = nodeRadius(seg, node) * 2;
      const bw = isJunction(seg, node) ? 3 : 2;
      return L.marker([node.lat, node.lng], {
        interactive: false,
        icon: L.divIcon({
          className: 'node-icon',
          html: `<div class="nd" style="width:${d}px;height:${d}px;`
              + `background:${conicFill(cols)};border-width:${bw}px"></div>`,
          iconSize: [d, d],
          iconAnchor: [d / 2, d / 2],
        }),
      }).addTo(map);
    });

    mapLayers.push({ id: seg.id, line, overlays, markers });
  }
}

function nodeRadius(seg, node) {
  if (isJunction(seg, node)) return 9;
  const idx = seg.nodes.indexOf(node);
  return (idx === 0 || idx === seg.nodes.length - 1) ? 7 : 4;
}

// CSS conic-gradient for the map markers; one wedge per colour.
function conicFill(colors) {
  if (colors.length === 1) return colors[0];
  const step = 100 / colors.length;
  return 'conic-gradient(' +
    colors.map((c, i) => `${c} ${i * step}% ${(i + 1) * step}%`).join(', ') + ')';
}

function nodeTooltip(seg, node) {
  const bits = [`seg ${seg.id} · node ${node.id}`];
  if (node.ref) bits.push(`→ seg ${node.ref.segment} node ${node.ref.node}`);
  if (node.role) bits.push(`role: ${node.role}`);
  if (node.boundary) {
    const b = [];
    if (node.boundary.spawn) b.push('spawn');
    if (node.boundary.sink)  b.push('sink');
    bits.push(b.length ? b.join(' + ') : 'boundary (neither)');
  } else if (isDangling(seg, node)) {
    bits.push('dangling — needs a boundary');
  }
  return bits.join('<br>');
}

// ─── PROJECTION ────────────────────────────────────────────────

function latLngToMetres(lat, lng) {
  const mPerDegLat = 111320;
  const mPerDegLng = 111320 * Math.cos(state.refLat * Math.PI / 180);
  return {
    x:  (lng - state.refLng) * mPerDegLng,
    y: -(lat - state.refLat) * mPerDegLat,
  };
}

// ─── VIEW SYNC ─────────────────────────────────────────────────
// Map and preview show the same ground. Pan or zoom either one and the
// other follows. `syncing` breaks the feedback loop — without it each
// panel would keep re-driving the other.

let syncing = false;

function metresToLatLng(mx, my) {
  const mPerDegLat = 111320;
  const mPerDegLng = 111320 * Math.cos(state.refLat * Math.PI / 180);
  return [state.refLat - my / mPerDegLat, state.refLng + mx / mPerDegLng];
}

// Ground metres covered by one screen pixel at a given Leaflet zoom.
function metresPerPixel(lat, mapZoom) {
  return 156543.03392 * Math.cos(lat * Math.PI / 180) / Math.pow(2, mapZoom);
}

function syncCanvasToMap() {
  if (syncing || state.refLat === null) return;
  syncing = true;

  const c = map.getCenter();
  const mpp = metresPerPixel(c.lat, map.getZoom());
  state.zoom = 1 / mpp;

  const m = latLngToMetres(c.lat, c.lng);
  state.panX = canvas.width / 2 - m.x * state.zoom;
  state.panY = canvas.height / 2 - m.y * state.zoom;

  drawPreview();
  syncing = false;
}

function syncMapToCanvas() {
  if (syncing || state.refLat === null) return;
  syncing = true;

  const mx = (canvas.width / 2 - state.panX) / state.zoom;
  const my = (canvas.height / 2 - state.panY) / state.zoom;
  const [lat, lng] = metresToLatLng(mx, my);

  const z = Math.log2(156543.03392 * Math.cos(lat * Math.PI / 180) * state.zoom);
  map.setView([lat, lng], Math.max(2, Math.min(19, z)), { animate: false });

  syncing = false;
}

map.on('move', syncCanvasToMap);
map.on('zoom', syncCanvasToMap);

// ─── CANVAS PREVIEW ────────────────────────────────────────────

const canvas = document.getElementById('sim-canvas');
const ctx = canvas.getContext('2d');

function resizeCanvas() {
  const p = document.getElementById('sim-panel');
  canvas.width = p.clientWidth;
  canvas.height = p.clientHeight;
  if (state.refLat !== null) syncCanvasToMap();
  else drawPreview();
}
window.addEventListener('resize', resizeCanvas);

canvas.addEventListener('mousedown', e => {
  if (e.button === 1 || e.button === 2 || e.button === 0) {
    e.preventDefault();
    state.isPanning = true;
    state.panStart = { x: e.clientX - state.panX, y: e.clientY - state.panY };
  }
});
canvas.addEventListener('mousemove', e => {
  if (!state.isPanning) return;
  state.panX = e.clientX - state.panStart.x;
  state.panY = e.clientY - state.panStart.y;
  drawPreview();
  syncMapToCanvas();
});
canvas.addEventListener('mouseup', () => { state.isPanning = false; });
canvas.addEventListener('mouseleave', () => { state.isPanning = false; });
canvas.addEventListener('contextmenu', e => e.preventDefault());
canvas.addEventListener('wheel', e => {
  e.preventDefault();
  const f = e.deltaY < 0 ? 1.15 : 0.87;
  const r = canvas.getBoundingClientRect();
  const mx = e.clientX - r.left, my = e.clientY - r.top;
  state.panX = mx - (mx - state.panX) * f;
  state.panY = my - (my - state.panY) * f;
  state.zoom *= f;
  drawPreview();
  syncMapToCanvas();
}, { passive: false });

function worldToScreen(mx, my) {
  return { x: mx * state.zoom + state.panX, y: my * state.zoom + state.panY };
}

function drawPreview() {
  ctx.clearRect(0, 0, canvas.width, canvas.height);

  ctx.save();
  ctx.strokeStyle = 'rgba(255,255,255,0.04)';
  ctx.lineWidth = 1;
  const gs = Math.max(8, 100 * state.zoom);
  for (let x = state.panX % gs; x < canvas.width;  x += gs) {
    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, canvas.height); ctx.stroke();
  }
  for (let y = state.panY % gs; y < canvas.height; y += gs) {
    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(canvas.width, y); ctx.stroke();
  }
  ctx.restore();

  if (state.refLat === null) return;

  const o = worldToScreen(0, 0);
  ctx.save();
  ctx.strokeStyle = 'rgba(255,255,255,0.12)';
  ctx.setLineDash([4, 4]);
  ctx.beginPath(); ctx.moveTo(o.x, 0); ctx.lineTo(o.x, canvas.height); ctx.stroke();
  ctx.beginPath(); ctx.moveTo(0, o.y); ctx.lineTo(canvas.width, o.y); ctx.stroke();
  ctx.restore();

  buildSharing();
  const sel = state.selected != null ? findSeg(state.selected) : null;
  const kin = sel ? neighboursOf(sel) : new Set();

  for (const seg of state.segments) {
    drawSegment(seg, seg.id === state.selected, false, kin.has(seg.id), sel);
  }
  if (state.current) drawSegment(state.current, false, true, false, sel);
}

function drawSegment(seg, selected, active, kin, sel) {
  if (!seg.nodes.length) return;

  const pts = seg.nodes.map(n => {
    const m = latLngToMetres(n.lat, n.lng);
    return worldToScreen(m.x, m.y);
  });
  const color = TYPE_COLOR[seg.type] || '#fff';
  const roadW = seg.lanes * LANE_WIDTH_M * state.zoom;

  ctx.save();

  if (pts.length >= 2) {
    const closed = seg.closed && seg.nodes.length > 2;
    const trace = () => {
      ctx.beginPath();
      ctx.moveTo(pts[0].x, pts[0].y);
      for (let i = 1; i < pts.length; i++) ctx.lineTo(pts[i].x, pts[i].y);
      if (closed) ctx.closePath();
      ctx.stroke();
    };

    ctx.strokeStyle = color;
    ctx.lineWidth = Math.max(3, roadW);
    ctx.lineCap = 'round';
    ctx.lineJoin = 'round';
    ctx.globalAlpha = active ? 0.6 : 0.9;
    trace();

    if (selected) {
      ctx.globalAlpha = 1;
      ctx.strokeStyle = '#ffffff';
      ctx.lineWidth = Math.max(2, roadW * 0.45);
      ctx.setLineDash([10, 10]);
      trace();
      ctx.setLineDash([]);
    } else if (kin && sel) {
      // Only the shared edges, not the whole neighbour.
      ctx.globalAlpha = 1;
      ctx.strokeStyle = TYPE_COLOR[sel.type];
      ctx.lineWidth = Math.max(3, roadW * 0.6);
      ctx.setLineDash([8, 8]);
      for (const [a, b] of sharedEdges(seg, sel.id)) {
        ctx.beginPath();
        ctx.moveTo(pts[a].x, pts[a].y);
        ctx.lineTo(pts[b].x, pts[b].y);
        ctx.stroke();
      }
      ctx.setLineDash([]);
    }

    // No lane dividers. The old version offset each edge by its own normal
    // and joined them with a bare lineTo, so every bend drew a diagonal
    // across the corner that read as a second road doubling back. Lane
    // count is carried by road width and the label instead.
  }

  ctx.globalAlpha = 1;
  seg.nodes.forEach((node, i) => {
    const junction = isJunction(seg, node);
    const r = Math.max(3, junction ? 8 : ((i === 0 || i === seg.nodes.length - 1) ? 6 : 4));
    const cols = nodeColors(seg, node);

    // One wedge per segment type meeting here, so a shared node shows both
    // colours instead of picking a winner.
    const step = (Math.PI * 2) / cols.length;
    cols.forEach((c, k) => {
      ctx.beginPath();
      if (cols.length === 1) {
        ctx.arc(pts[i].x, pts[i].y, r, 0, Math.PI * 2);
      } else {
        ctx.moveTo(pts[i].x, pts[i].y);
        ctx.arc(pts[i].x, pts[i].y, r, -Math.PI / 2 + k * step, -Math.PI / 2 + (k + 1) * step);
        ctx.closePath();
      }
      ctx.fillStyle = c;
      ctx.fill();
    });

    ctx.beginPath();
    ctx.arc(pts[i].x, pts[i].y, r, 0, Math.PI * 2);
    ctx.strokeStyle = junction ? '#ffffff' : '#000';
    ctx.lineWidth = junction ? 2 : 1.5;
    ctx.stroke();
  });

  if (pts.length >= 2) {
    const mid = pts[Math.floor(pts.length / 2)];
    ctx.font = "bold 10px 'JetBrains Mono', monospace";
    ctx.fillStyle = '#fff';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.shadowColor = 'rgba(0,0,0,0.9)';
    ctx.shadowBlur = 4;
    ctx.fillText(segLabel(seg), mid.x, mid.y - Math.max(10, roadW / 2 + 8));
    ctx.shadowBlur = 0;
  }
  ctx.restore();
}

function segLabel(seg) {
  if (seg.type === 'highway') {
    return `${seg.route || 'HWY'} ${seg.direction || '?'} ${seg.lanes}L`;
  }
  if (seg.type === 'ramp') {
    const n = seg.ramp.number ? ` ${seg.ramp.number}` : '';
    return `${seg.ramp.kind.toUpperCase()}-RAMP${n}`;
  }
  return `MERGE ${seg.lanes}L`;
}

// ─── TOPBAR ────────────────────────────────────────────────────

function setType(t) {
  state.type = t;
  state.lanes = LANE_DEFAULT[t];
  document.getElementById('lane-display').textContent = state.lanes;

  document.querySelectorAll('.tool-btn').forEach(b => b.classList.remove('active'));
  const btn = document.getElementById(`btn-${t}`);
  if (btn) btn.classList.add('active');

  const hw = t === 'highway';
  document.getElementById('hw-defaults').hidden = !hw;
  document.getElementById('hw-divider').hidden = !hw;

  // Retype the in-progress segment so a mid-draw change takes effect.
  if (state.current) {
    state.current.type = t;
    state.current.lanes = state.lanes;
    if (t === 'highway') {
      state.current.route = state.route;
      state.current.direction = state.direction;
      delete state.current.ramp;
    } else if (t === 'ramp') {
      state.current.ramp = state.current.ramp || { number: '', kind: 'on' };
      delete state.current.route;
      delete state.current.direction;
    } else {
      delete state.current.ramp;
      delete state.current.route;
      delete state.current.direction;
    }
    if (currentLine) currentLine.setStyle({ color: TYPE_COLOR[t] });
  }
  drawPreview();
}

function changeLanes(d) {
  state.lanes = Math.max(1, Math.min(6, state.lanes + d));
  document.getElementById('lane-display').textContent = state.lanes;
  if (state.current) state.current.lanes = state.lanes;
  drawPreview();
}

document.getElementById('draw-route').addEventListener('input', e => {
  state.route = e.target.value;
  if (state.current && state.current.type === 'highway') state.current.route = state.route;
  drawPreview();
});

document.getElementById('draw-direction').addEventListener('change', e => {
  state.direction = e.target.value;
  if (state.current && state.current.type === 'highway') state.current.direction = state.direction;
  drawPreview();
});

function undoLastNode() {
  if (!state.current) return;
  if (state.current.nodes.length > 1) {
    state.current.nodes.pop();
    const m = currentMarkers.pop();
    if (m) map.removeLayer(m);
    syncCurrentLine();
  } else {
    cancelCurrent();
  }
  drawPreview();
}

function clearAll() {
  if (!confirm('Clear all segments?')) return;
  cancelCurrent();
  state.segments = [];
  state.selected = null;
  state.nextSegId = 1;
  rebuildMapLayers();
  refreshAll();
  updateStatus('Cleared');
}

// ─── SEGMENT LIST ──────────────────────────────────────────────

function updateSegList() {
  document.getElementById('seg-count').textContent = state.segments.length;
  const list = document.getElementById('seg-list');
  list.querySelectorAll('.seg-item').forEach(el => el.remove());

  for (const seg of state.segments) {
    const el = document.createElement('div');
    el.className = 'seg-item' + (seg.id === state.selected ? ' selected' : '');
    el.dataset.id = seg.id;
    el.innerHTML = `
      <div class="seg-dot" style="background:${TYPE_COLOR[seg.type]}"></div>
      <div class="seg-info">
        <div class="seg-name">#${seg.id} ${segLabel(seg)}</div>
        <div class="seg-meta">${seg.nodes.length} nodes</div>
      </div>
      <button class="seg-del" title="Delete">&times;</button>`;
    el.querySelector('.seg-del').addEventListener('click', ev => {
      ev.stopPropagation();
      deleteSeg(seg.id);
    });
    el.addEventListener('click', () => selectSeg(seg.id));
    list.appendChild(el);
  }
}

function selectSeg(id) {
  state.selected = state.selected === id ? null : id;
  rebuildMapLayers();
  refreshAll();
}

// Deleting orphans any ref pointing into this segment. Null them and say
// how many — silently leaving dead refs would export a broken network.
function deleteSeg(id) {
  const seg = state.segments.find(s => s.id === id);
  if (!seg) return;

  let orphaned = 0;
  for (const other of state.segments) {
    if (other.id === id) continue;
    for (const n of other.nodes) {
      if (n.ref && n.ref.segment === id) { n.ref = null; orphaned++; }
    }
  }

  state.segments = state.segments.filter(s => s.id !== id);
  if (state.selected === id) state.selected = null;

  rebuildMapLayers();
  refreshAll();
  updateStatus(orphaned
    ? `Deleted #${id} — cleared ${orphaned} ref${orphaned === 1 ? '' : 's'} that pointed into it`
    : `Deleted #${id}`);
}

// ─── INSPECTOR ─────────────────────────────────────────────────

function updateInspector() {
  const seg = state.selected != null ? state.segments.find(s => s.id === state.selected) : null;
  const body = document.getElementById('insp-body');
  const empty = document.getElementById('insp-empty');
  const title = document.getElementById('insp-title');

  if (!seg) {
    title.textContent = 'Nothing selected';
    body.hidden = true;
    empty.hidden = false;
    return;
  }

  title.textContent = `#${seg.id} ${seg.type}`;
  body.hidden = false;
  empty.hidden = true;

  document.getElementById('insp-lanes').value = seg.lanes;

  const isHw = seg.type === 'highway';
  const isRamp = seg.type === 'ramp';
  const isMerge = seg.type === 'merge';

  document.getElementById('insp-highway').hidden = !isHw;
  document.getElementById('insp-ramp').hidden = !isRamp;
  document.getElementById('insp-merge').hidden = !isMerge;

  if (isHw) {
    document.getElementById('insp-route').value = seg.route || '';
    document.getElementById('insp-direction').value = seg.direction || 'N';
  }

  if (isRamp) {
    document.getElementById('insp-ramp-number').value = seg.ramp.number || '';
    document.getElementById('insp-kind-on').classList.toggle('active', seg.ramp.kind === 'on');
    document.getElementById('insp-kind-off').classList.toggle('active', seg.ramp.kind === 'off');
  }

  if (isMerge) renderRoles(seg);
  renderBoundaries(seg);
}

function renderRoles(seg) {
  const host = document.getElementById('insp-roles');
  host.innerHTML = '';
  const ends = [seg.nodes[0], seg.nodes[seg.nodes.length - 1]].filter(Boolean);

  for (const node of ends) {
    const row = document.createElement('div');
    row.className = 'role-row';
    row.innerHTML = `
      <span class="role-node">node ${node.id}</span>
      <button data-r="highway">Hwy</button>
      <button data-r="ramp">Ramp</button>`;
    row.querySelectorAll('button').forEach(b => {
      b.classList.toggle('active', node.role === b.dataset.r);
      b.addEventListener('click', () => setNodeRole(node.id, b.dataset.r));
    });
    host.appendChild(row);
  }
}

function renderBoundaries(seg) {
  const group = document.getElementById('insp-boundary');
  const host = document.getElementById('insp-boundary-list');
  const dangling = danglingNodes(seg);

  group.hidden = dangling.length === 0;
  host.innerHTML = '';

  for (const node of dangling) {
    const b = node.boundary || { spawn: false, sink: false };
    const row = document.createElement('div');
    row.className = 'bnd-row';
    row.innerHTML = `
      <span class="bnd-node">node ${node.id}</span>
      <label><input type="checkbox" data-k="spawn"${b.spawn ? ' checked' : ''}> spawn</label>
      <label><input type="checkbox" data-k="sink"${b.sink ? ' checked' : ''}> sink</label>`;
    row.querySelectorAll('input').forEach(inp => {
      inp.addEventListener('change', () => {
        node.boundary = node.boundary || { spawn: false, sink: false };
        node.boundary[inp.dataset.k] = inp.checked;
        rebuildMapLayers();
        updateIssues();
        drawPreview();
      });
    });
    host.appendChild(row);
  }
}

function setNodeRole(nodeId, role) {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg) return;
  const node = seg.nodes.find(n => n.id === nodeId);
  if (!node) return;
  node.role = node.role === role ? null : role;
  updateInspector();
  updateIssues();
  rebuildMapLayers();
}

function setRampKind(kind) {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg || seg.type !== 'ramp') return;
  seg.ramp.kind = kind;
  updateInspector();
  updateSegList();
  drawPreview();
}

document.getElementById('insp-lanes').addEventListener('input', e => {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg) return;
  const v = parseInt(e.target.value, 10);
  if (!Number.isNaN(v)) seg.lanes = Math.max(1, Math.min(6, v));
  updateSegList();
  drawPreview();
});

document.getElementById('insp-route').addEventListener('input', e => {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg || seg.type !== 'highway') return;
  seg.route = e.target.value;
  updateSegList();
  drawPreview();
});

document.getElementById('insp-direction').addEventListener('change', e => {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg || seg.type !== 'highway') return;
  seg.direction = e.target.value;
  updateSegList();
  updateIssues();
  drawPreview();
});

document.getElementById('insp-ramp-number').addEventListener('input', e => {
  const seg = state.segments.find(s => s.id === state.selected);
  if (!seg || seg.type !== 'ramp') return;
  seg.ramp.number = e.target.value;
  updateSegList();
  drawPreview();
});

// ─── CHAINS ────────────────────────────────────────────────────
// Highway segments linked end-to-end. Only endpoint-to-endpoint refs
// count — a ramp meeting a highway mid-span is not a chain link.

function endpointLink(seg) {
  // Which other highway segments does this one touch at its own endpoints?
  const links = [];
  const ends = [seg.nodes[0], seg.nodes[seg.nodes.length - 1]];

  ends.forEach((node, i) => {
    if (!node) return;
    const which = i === 0 ? 'first' : 'last';

    if (node.ref) {
      const other = state.segments.find(s => s.id === node.ref.segment);
      if (other && other.type === 'highway' && isEndpointOf(other, node.ref.node)) {
        links.push({ other: other.id, which });
      }
    }
    for (const other of state.segments) {
      if (other.id === seg.id || other.type !== 'highway') continue;
      for (const n of other.nodes) {
        if (n.ref && n.ref.segment === seg.id && n.ref.node === node.id
            && isEndpointOf(other, n.id)) {
          links.push({ other: other.id, which });
        }
      }
    }
  });
  return links;
}

function isEndpointOf(seg, nodeId) {
  if (!seg.nodes.length) return false;
  return seg.nodes[0].id === nodeId || seg.nodes[seg.nodes.length - 1].id === nodeId;
}

function buildChains() {
  const highways = state.segments.filter(s => s.type === 'highway');
  const adj = new Map();
  highways.forEach(s => adj.set(s.id, new Set()));

  for (const seg of highways) {
    for (const link of endpointLink(seg)) {
      if (!adj.has(link.other)) continue;
      adj.get(seg.id).add(link.other);
      adj.get(link.other).add(seg.id);
    }
  }

  const seen = new Set();
  const chains = [];

  for (const seg of highways) {
    if (seen.has(seg.id)) continue;

    // Collect the component.
    const comp = [];
    const stack = [seg.id];
    while (stack.length) {
      const id = stack.pop();
      if (seen.has(id)) continue;
      seen.add(id);
      comp.push(id);
      adj.get(id).forEach(n => { if (!seen.has(n)) stack.push(n); });
    }

    // Walk it from an end (degree 1) so the order is the road order.
    const start = comp.find(id => adj.get(id).size === 1) ?? comp[0];
    const ordered = [];
    const visited = new Set();
    let cur = start;
    while (cur != null && !visited.has(cur)) {
      visited.add(cur);
      ordered.push(cur);
      cur = [...adj.get(cur)].find(n => !visited.has(n));
    }
    comp.forEach(id => { if (!visited.has(id)) ordered.push(id); });

    const head = state.segments.find(s => s.id === ordered[0]);
    chains.push({
      route: head.route || '',
      direction: head.direction || '',
      segments: ordered,
    });
  }
  return chains;
}

// ─── ISSUES ────────────────────────────────────────────────────

function collectIssues() {
  const errors = [], warnings = [];

  for (const seg of state.segments) {
    for (const node of seg.nodes) {
      if (isDangling(seg, node) && !node.boundary) {
        errors.push(`Seg #${seg.id} node ${node.id}: dangling end with no boundary set`);
      }
      if (node.boundary && !node.boundary.spawn && !node.boundary.sink) {
        warnings.push(`Seg #${seg.id} node ${node.id}: boundary is neither spawn nor sink`);
      }
      if (node.ref) {
        const target = findNode(node.ref.segment, node.ref.node);
        if (!target) {
          errors.push(`Seg #${seg.id} node ${node.id}: ref points at a node that no longer exists`);
        }
      }
    }

    if (seg.type === 'merge') {
      const roles = seg.nodes.filter(n => n.role).length;
      if (roles < 2) errors.push(`Seg #${seg.id}: merge needs both endpoint roles assigned`);
    }

    if (seg.type === 'highway' && !seg.direction) {
      warnings.push(`Seg #${seg.id}: highway has no direction`);
    }
  }

  for (const chain of buildChains()) {
    const routes = new Set(chain.segments
      .map(id => state.segments.find(s => s.id === id))
      .map(s => `${s.route}|${s.direction}`));
    if (routes.size > 1) {
      warnings.push(`Chain starting at #${chain.segments[0]}: mixed route or direction`);
    }
  }

  return { errors, warnings };
}

function updateIssues() {
  const { errors, warnings } = collectIssues();
  const panel = document.getElementById('issues');
  const list = document.getElementById('issue-list');
  const count = document.getElementById('issue-count');

  const total = errors.length + warnings.length;
  count.textContent = total;
  panel.hidden = total === 0;
  list.innerHTML = '';

  for (const msg of errors) {
    const el = document.createElement('div');
    el.className = 'issue-row err';
    el.textContent = msg;
    list.appendChild(el);
  }
  for (const msg of warnings) {
    const el = document.createElement('div');
    el.className = 'issue-row warn';
    el.textContent = msg;
    list.appendChild(el);
  }
  return { errors, warnings };
}

function refreshAll() {
  updateSegList();
  updateInspector();
  updateIssues();
  drawPreview();
}

// ─── EXPORT ────────────────────────────────────────────────────

function exportJSON() {
  if (!state.segments.length) { alert('No segments to export.'); return; }

  const { errors } = updateIssues();
  if (errors.length) {
    alert(`Export blocked — ${errors.length} error${errors.length === 1 ? '' : 's'}.\n\n`
          + errors.slice(0, 8).join('\n')
          + (errors.length > 8 ? `\n… and ${errors.length - 8} more` : ''));
    return;
  }

  const out = {
    meta: {
      version: 3,
      refLat: state.refLat,
      refLng: state.refLng,
      createdAt: new Date().toISOString(),
    },
    segments: state.segments.map(seg => {
      const s = { id: seg.id, type: seg.type, lanes: seg.lanes };

      if (seg.type === 'highway') {
        s.route = seg.route || '';
        s.direction = seg.direction || '';
      } else if (seg.type === 'ramp') {
        s.ramp = { number: seg.ramp.number || '', kind: seg.ramp.kind };
      }

      s.nodes = seg.nodes.map(n => {
        const m = latLngToMetres(n.lat, n.lng);
        const o = {
          id: n.id,
          lat: n.lat, lng: n.lng,
          mx: +m.x.toFixed(2), my: +m.y.toFixed(2),
        };
        if (n.ref)      o.ref = { segment: n.ref.segment, node: n.ref.node };
        if (n.boundary) o.boundary = { spawn: !!n.boundary.spawn, sink: !!n.boundary.sink };
        if (n.role)     o.role = n.role;
        return o;
      });

      // Consecutive pairs, by node ID. Redundant within a segment, but it
      // gives the parser one uniform representation.
      s.closed = !!seg.closed;
      s.edges = edgesOf(seg).map(([a, b]) =>
        ({ from: seg.nodes[a].id, to: seg.nodes[b].id }));
      return s;
    }),
    chains: buildChains(),
  };

  download(out, 'roads.json');
  updateStatus(`Exported ${out.segments.length} segments, ${out.chains.length} chains`);
}

// ─── SAVE / LOAD ───────────────────────────────────────────────

function saveWork() {
  download({
    version: 3,
    refLat: state.refLat,
    refLng: state.refLng,
    nextSegId: state.nextSegId,
    draw: { type: state.type, lanes: state.lanes, route: state.route, direction: state.direction },
    segments: state.segments,
  }, 'editor_save.json');
  updateStatus('Saved → editor_save.json');
}

function loadWork() {
  const input = document.createElement('input');
  input.type = 'file';
  input.accept = '.json';
  input.onchange = e => {
    const file = e.target.files[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = ev => {
      try {
        const data = JSON.parse(ev.target.result);
        if (!Array.isArray(data.segments)) throw new Error('no segments array');

        cancelCurrent();
        state.refLat = data.refLat;
        state.refLng = data.refLng;
        state.segments = data.segments;
        state.selected = null;
        state.nextSegId = data.nextSegId
          || Math.max(0, ...data.segments.map(s => s.id)) + 1;

        // Older saves may lack the per-segment node counter.
        for (const seg of state.segments) {
          if (seg.nextNodeId == null) {
            seg.nextNodeId = Math.max(-1, ...seg.nodes.map(n => n.id)) + 1;
          }
          if (seg.closed == null) seg.closed = false;
        }

        if (data.draw) {
          state.type = data.draw.type || 'highway';
          state.lanes = data.draw.lanes || LANE_DEFAULT[state.type];
          state.route = data.draw.route || '';
          state.direction = data.draw.direction || 'N';
          document.getElementById('draw-route').value = state.route;
          document.getElementById('draw-direction').value = state.direction;
          setType(state.type);
        }

        rebuildMapLayers();
        if (state.segments.length) {
          const all = state.segments.flatMap(s => s.nodes.map(n => [n.lat, n.lng]));
          if (all.length) map.fitBounds(all, { padding: [40, 40] });
        }
        syncCanvasToMap();

        refreshAll();
        updateStatus(`Loaded ${state.segments.length} segments from ${file.name}`);
      } catch (err) {
        alert('Failed to load: ' + err.message);
      }
    };
    reader.readAsText(file);
  };
  input.click();
}

function download(obj, filename) {
  const blob = new Blob([JSON.stringify(obj, null, 2)], { type: 'application/json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = filename;
  a.click();
  URL.revokeObjectURL(a.href);
}

// ─── MISC ──────────────────────────────────────────────────────

function updateStatus(msg) {
  document.getElementById('status').textContent = msg;
}

document.addEventListener('keydown', e => {
  if (e.target.matches('input, select, textarea')) return;
  if (e.key === 'Enter') finishSegment();
  if (e.key === 'Escape') { cancelCurrent(); drawPreview(); }
  if ((e.key === 'z' || e.key === 'Z') && (e.ctrlKey || e.metaKey)) undoLastNode();
  if (e.key === 'Delete' && state.selected != null) deleteSeg(state.selected);
});

// ─── BOOT ──────────────────────────────────────────────────────

resizeCanvas();
setType('highway');
refreshAll();
updateStatus('Click on the satellite map to start placing road nodes');