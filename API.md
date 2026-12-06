# Forma API and Collaborate mode

Scripts, agents and other people can work on the model open in a running Forma while you watch it change.

## Local API

At start Forma listens on a socket only your user can open:
`$XDG_RUNTIME_DIR/forma-api.sock`. If another Forma already holds that socket, it uses `forma-api-<pid>.sock` instead.
Turn it on or off with **Collaborate > Local API**. **Collaborate > Copy API Socket Path** copies the socket's path.

```sh
forma-api help                                   # every method and its parameters
forma-api call doc.info
forma-api call mesh.polygon '{"points": [[0,0,0],[2,0,0],[2,1,0],[0,1,0]]}'
forma-api eval build.js                          # JavaScript run inside Forma, one Undo step
forma-api screenshot view.png --width 1280
forma-api watch                                  # one line per change
```

From Python, the client works as a module:

```python
from forma_api import Forma
f = Forma()
face = f.mesh.polygon(points=[[0,0,0],[1,0,0],[1,1,0],[0,1,0]])["faces"][0]
f.mesh.pushPull(face=face, distance=2)
```

## Protocol

Messages are newline-delimited JSON (one UTF-8 object per line):

| | |
|---|---|
| request | `{"id": any, "method": "group.name", "params": {...}}` |
| answer  | `{"id": same, "result": ...}` or `{"id": same, "error": "text"}` |
| subscribe | `{"id": n, "subscribe": true}`, then `{"event":"changed","rev","what"}` after every change |
| identify | `{"name": "..."}`: who the steps this connection makes are credited to in the History (default `API`; `forma-api --name`, or `$FORMA_API_NAME`) |

- **Undo:** each editing call is one Undo step named `API: <method>`. `op.begin` / `op.commit` / `op.cancel` group several calls into one step. A call that fails changes nothing.
- **Scripts:** `script.eval {code}` runs JavaScript with `forma.<group>.<method>(params)` and `log(...)`. The whole run is one Undo step, and a run that throws is undone. It answers `{value, log}`. **Collaborate > Script Console** (Ctrl+Alt+J) is the same thing inside the app.

Method groups:

| Group | What it covers |
|---|---|
| `api.*` | help, version |
| `doc.*` | info, new, open, save, export, import, json, setJson |
| `history.*` | undo, redo, state, list (every step with its author), jump |
| `op.*` | begin, commit, cancel |
| `mesh.*` | get, line, polygon, add, pushPull, transform, setVertices, erase, reverse, soften |
| `primitive.*` | kinds, add |
| `component.*`, `instance.*` | list, make, transform, clone, erase, set, open, close |
| `material.*` | list, add, paint |
| `selection.*` | get, set |
| `view.*` | screenshot, camera, zoomExtents, standard, style (only in the app) |
| `session.*` | info, host, join, leave, chat |

`forma-api help` lists every method with its parameters.

## History

**Window > History** works like Chroma's History panel, with one addition: every step carries the name of whoever made it.
- The list runs oldest first. Steps after the current one are undone and shown greyed.
- Clicking a step goes back or forward to it. The buttons are Start, Undo, Redo and Last.
- Your own steps carry your Collaborate name. Steps from a session peer carry that peer's name, and steps from an API client carry the name the client gave.
- In a session, the panel shows the shared model's history, which the host keeps, and a click on any person's Forma moves everyone there.

## Collaborate (LAN)

1. **Host Session…** shares your model on a TCP port (default 47800) with a password.
2. Other people pick **Join Session…** with your address, the port and the password. Their open model is replaced by the shared one.

How a session works:

- **Changes:** everyone edits with the normal tools.
  - The host's model is authoritative. Each change, from the host or an editor, becomes a new revision, and the whole model is sent to every editor.
  - An editor whose change was built on an out-of-date revision has it turned down and receives the current model.
- **Undo:** an editor's Undo and Redo are carried out by the host on the shared model.
- **Seeing each other:** each person's camera is drawn in the others' views with their name. **People** jumps your view to look from where someone else is looking.
- **Messages:** **Send Message** shows text in everyone's status bar.

Scripts and agents on other machines join as API clients:

```sh
forma-api --host 192.168.1.20 --password ...
```

### Security

- The password is never sent. Peers prove they know it with HMAC-SHA256 over a random nonce, and a wrong password is answered only after a delay.
- Remote peers cannot touch the host's files. These are refused to them, including from inside `script.eval`:
  - `doc.open`, `doc.save`, `doc.export`, `doc.import`
  - texture paths
  - `session.host`, `session.join`, `session.leave`
  - `view.screenshot` writing to a path (remote peers get the image as base64 instead)
- **Traffic is not encrypted.** Use a session only on a network you trust, or over a VPN or SSH tunnel.
