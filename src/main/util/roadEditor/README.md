# Road Editor

A single-file tool, `road-editor.html`, for tracing road centerlines over
satellite imagery and exporting them as `roads.json` for the C++ loader.
Leaflet and the map imagery load from the network, so you need a connection.

## Start it

```bash
cd src/main/util/roadEditor
python3 -m http.server 8000
```

Open `http://localhost:8000/road-editor.html`.

The left panel is the map. The right panel previews the generated lanes and
follows the map unless you turn off **Follow map**.

## Drawing

Pick a type, then click along the **centerline** in the direction of travel.
Clicking near an existing node shares it.

| Key | Action |
|---|---|
| `1` `2` `3` `4` | Draw highway / on-ramp / off-ramp / merge |
| `V` | Select mode |
| `Enter` or double-click | Finish the segment |
| `Backspace` | Remove the last placed node |
| `Esc` | Discard the draft, or clear the selection |
| `[` `]` | Fewer / more lanes to draw |
| `Ctrl`/`Cmd` + `Z` | Undo (add `Shift`, or use `Ctrl`+`Y`, to redo) |
| `D` | Reverse the selected segment |
| `Delete` | Delete the selected segment |
| `F` / `L` / `P` | Fit the preview / toggle follow / toggle the preview panel |

In Select mode, drag a node to move it, click a hollow midpoint to add one, and
Alt-click a node to remove it. Dragging a shared node moves only that segment's
copy, so move the other segment's copy to match.

### Merge zones

A merge takes exactly three clicks, in the direction of travel:

- **Converging** (on-ramp): merge start, taper start, merge end
- **Diverging** (off-ramp): diverge point, taper end, ramp start

The editor guesses which kind it is; change it under **Zone** if it's wrong.
The highway end (the last node when converging, the first when diverging) links
to the nearest highway node within 35 m.

## Heights

Heights come from the public Terrain Tiles set (USGS data in the US). New and
reshaped segments fill in by themselves about a second after you stop editing.

For a map made before heights existed, **Load JSON**, press **Fill heights**,
then **Export JSON**. Export also fills anything still missing. If the server
can't be reached, the map still exports and those segments are treated as flat.

## Saving and loading

**Export JSON** downloads `roads.json`, and **Load JSON** reads it back. There is
no autosave, so export before closing the tab.

Export is blocked while any segment is incomplete (drawn in red):

- A highway without a name
- A ramp without **Connects to** set
- A merge whose highway end isn't linked

The loader reads `src/main/cpp/roads.json`, so copy a new export there.
