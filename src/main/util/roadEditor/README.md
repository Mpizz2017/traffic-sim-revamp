# Road Editor — Running It

## Files

Three files, all in the same folder:

```
roadEditor/
  index.html    markup only
  styles.css    all styling
  app.js        the editor
```

Nothing else is needed. Leaflet and the fonts come from CDNs at runtime, so
you need a network connection the first time.

## Start it

```bash
cd ~/git/traffic-sim-revamp/src/main/util/roadEditor
python3 -m http.server 8000
```

Open `http://localhost:8000`.

`npx serve` works too if you'd rather use Node.

You *can* double-click `index.html` and run it over `file://` — the editor
works — but a server is worth the extra command. Over `file://` the browser
blocks `fetch()` for local JSON, and it blocks ES modules outright, so if you
ever switch `app.js` to `<script type="module">` everything dies at once with
a CORS error that doesn't obviously point at the cause.

### Checking it started

The server log should show three 200s:

```
"GET / HTTP/1.1" 200
"GET /styles.css HTTP/1.1" 200
"GET /app.js HTTP/1.1" 200
```

A 404 on `favicon.ico` is normal — the browser asks every site for a tab icon.
A 404 on `app.js` or `styles.css` means the file isn't in the folder you're
serving from.

## Drawing

The left panel is satellite imagery; the right is the simulation preview. The
two are locked together — pan or zoom either one and the other follows.

Roads are drawn as **outlines**: trace one edge of the road, cross the end,
come back along the other edge, then click your first node to close the ring.

| Action | Result |
|---|---|
| Click empty map | Start a segment / add a node |
| Click an existing node | Share that node — a ref is written |
| Click an existing line | Split it there, and share the new node |
| Click your own first node | Close the outline and finish |
| `Enter` | Finish without closing |
| Double-click | Finish |
| `Esc` | Discard the segment in progress |
| `Ctrl`/`Cmd` + `Z` | Remove the last node |
| `Shift` + click | Select a segment |
| `Delete` | Delete the selected segment |

### Reading the map

A ring follows the cursor showing what the next click will do:

- **White** — snap to that node
- **Amber** — split that edge
- **Purple** — close and finish

Nodes are coloured by what meets there. A node shared between a highway and a
merge is drawn half blue, half amber — one wedge per segment type. Shared
nodes are also drawn larger. **Red** means an open end with no boundary set,
which blocks export; **green** means that end is marked.

Selecting a segment dashes it end to end in white, and dashes any neighbour
only along the edges it actually shares. One shared node is a touch and gets
no dashes; two adjacent shared nodes is a cap join and does.

## Setting attributes

Draw defaults live in the topbar: type, lanes, and — for highways — route and
direction. Route and direction are sticky, so every new highway segment
inherits whatever's set until you change it.

Per-segment editing is the inspector, top-left of the preview panel. Select a
segment from the list or with Shift+click.

- **Highway** — route, direction
- **Ramp** — number, on/off
- **Merge** — which end is the highway side, which is the ramp side
- **Open ends** — spawn and sink checkboxes, on any segment with a free end

## Export

**Save 💾** writes `editor_save.json`, the full editor state. **Load 📂** reads
it back. Use this for work in progress — it round-trips everything including
draw defaults.

**Export JSON ↓** writes `roads.json` for the parser. It refuses to write while
there are blocking errors. The issues panel lists them live as you work, so
they shouldn't be a surprise at export time:

- An open end with no boundary set
- A ref pointing at a segment or node that no longer exists
- A merge missing its endpoint roles

Amber rows are warnings and don't block.

## When something looks wrong

**Buttons do nothing.** Every button is wired with an `onclick` attribute, so
its handler has to be a global. A `function name() {}` at the top level of
`app.js` works; a `const name = ...` inside a block does not, and neither does
anything under `<script type="module">`.

**No satellite imagery.** Check the network tab for the ArcGIS tile requests.
The map div also needs a height — that comes from `styles.css`, so if the
stylesheet 404s you get a zero-height map and no tiles.

**A segment won't close.** Closing is tested by position against your first
node, so a shared node sitting at the same coordinates can't steal the click.
If it still won't close, you're probably outside the 12px radius — zoom in.

**Deleting orphaned something.** Deleting a segment nulls every ref that
pointed into it and tells you how many. Those nodes turn red, because they're
open ends again and need boundaries.
