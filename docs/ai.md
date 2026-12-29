# AI assistants

An AI assistant can build and change Niveleer designs: it reads the timeline,
applies edits, looks at pictures of the model and, in the open window, sees what
you have selected. Each of its edits in the window is one undo step named
"AI: ...", so you stay in control.

The easiest way is the **AI Chat** panel in the window. Other programs connect in
two ways, both served by `niveleer-cli`:

| | How | Best for |
|---|---|---|
| **CLI + skill** | The assistant runs `niveleer-cli` commands in a terminal; a skill file tells it how | Coding assistants with a shell (Claude Code and similar): the fewest tokens |
| **MCP** | `niveleer-cli mcp` is a Model Context Protocol server over stdio | Programs that only speak MCP |

Neither opens a network port. The open window listens on a named pipe (Windows)
or a Unix socket (Linux, macOS) that only your user account can open. Switch it
off in **Settings → AI Assistant…** or with the **AI: on** badge in the status bar.

## AI chat in the window

The **AI** button beside the command search opens a panel where your own assistant works with the design in
**this** window. It runs a program you already have, under your own account:

| Program | State |
|---|---|
| Claude Code | checked with version 2.1 |
| opencode | checked with version 1.19 |
| Codex | **written from the description of its protocol and not yet tried with the real program** |

Niveleer does not include these programs and never reads or stores their sign-in.
**Settings → AI Assistant…** (or the **AI: on** badge) shows which ones are
there, with one button each: install, sign in, or chat.

1. Write what you want and press Enter (Shift+Enter starts a new line), or start from one
   of the pictures. What is selected in the view goes with the message: it is the chip above
   the input, and × leaves it out. **Ask AI** in the selection's menu opens the chat with it.
2. Attach pictures: paste, drop, or use the picture button; the camera button attaches the
   current view. A click on a small picture enlarges it. Not every opencode model takes
   pictures (its default one does not): the chat warns you, and the model menu marks those that do.
3. Every edit of the model appears as a card with a picture and **Undo**. Undo takes back
   exactly that change; when newer changes stand on it, the card says so.
4. A reference such as `f1.b1|f1:zmax` in an answer is a link: a click selects it in the view.

The button at the top chooses the program and its model; **Earlier chats** opens and
continues an old one. **⋯ → Debug** shows the raw messages and the program's error output.

### What needs your permission

Niveleer's own tools are allowed at once: their edits are undo steps. So are files inside the
chat's own folder, except the ones that configure the assistant. For everything else, such as a
command on the computer, a file elsewhere (also an export there) or a web page, the chat asks:
**Allow Once**, **Allow for This Chat** (exactly the same request) or **Deny**.
No option switches the questions off, and "always allow" rules from your own Claude Code
settings do not apply here. opencode reads your global settings too; the chat's folder
overrides their general permissions, but not permissions set for a particular agent.

### What a chat gets

Each chat has a folder: `%LOCALAPPDATA%\Niveleer\ai-sessions\<design>-<n>` on Windows,
`$XDG_STATE_HOME/niveleer/ai-sessions/<design>-<n>` (by default `~/.local/state/...`)
elsewhere. It holds the conversation (`chat.json`, `chat-images/`) and:

| Program | Instructions | Niveleer's tools | Started as |
|---|---|---|---|
| Claude Code | `CLAUDE.md` | `mcp.json` | `claude -p --input-format stream-json --output-format stream-json ...` |
| opencode | `AGENTS.md`, permissions in `opencode.json` | given when the session starts | `opencode acp` |
| Codex | `AGENTS.md` | `-c mcp_servers.niveleer...` for this run only | `codex app-server` |

The instructions name the open design and include the modelling guide, so the assistant can
start at once. Your own settings of these programs are never changed.

Folders are cleaned up when Niveleer starts: ones never used go after a day, chats
after 60 days without use. A folder that holds any file Niveleer did not write itself
always stays.

## Other programs

**Settings → AI Assistant… → Use from another program** has a button for each:

- **Claude Code in a terminal:** `claude mcp add niveleer -- "<path>/niveleer-cli" mcp`
- **Any MCP program:**
  `{"mcpServers": {"niveleer": {"command": "<path>/niveleer-cli", "args": ["mcp"]}}}`
- **Skill for Claude Code:** writes `~/.claude/skills/niveleer-modeling/SKILL.md`, which
  teaches it the commands below. The same works from a terminal: `niveleer-cli skill`
  (or `niveleer-cli skill <folder>` for another assistant).

Then ask, for example: *"Make a 60×40 mm plate, 4 mm thick, with a 6 mm hole in
the middle and rounded corners"*, or select some edges and say *"round these by
2 mm"*.

## Why it is cheap

Tool servers often cost many tokens before any work starts: every tool schema
is loaded into the model's context. Niveleer keeps that small:

- **Few tools.** Eleven tools; the CLI route loads none at all until a command runs.
- **Batches.** One `apply` call runs any number of edits, so building a part is
  one or two round trips instead of dozens.
- **Selectors instead of lookups.** `"@edges(f1, z)"` means "the vertical edges
  of body f1"; the assistant does not have to list all edges to pick them.
- **Short reports.** JSON with rounded numbers; the whole timeline only when asked.
- **Pictures drawn in software.** `render` needs no GPU and returns one PNG
  (four views at once with `"view": "sheet"`), so the assistant checks its work
  by looking, not by asking many questions.

## Commands

Every command prints JSON. Give a design file (`.mdl` or `.json`), or `live` for
the design open in the window.

```sh
niveleer-cli guide                                  # how models are built: read once
niveleer-cli types                                  # feature types
niveleer-cli types fillet                           # params of one type
niveleer-cli new part.mdl                           # an empty design
niveleer-cli inspect live                           # timeline health, parameters, bodies, sketch profiles
niveleer-cli inspect live --options '{"body":"f1"}' # its faces and edges with references
niveleer-cli apply live ops.json --options '{"png":"check.png","render":"sheet"}'
niveleer-cli render part.mdl view.png --options '{"view":"iso"}'
niveleer-cli inspect live --options '{"feature":"f2"}'   # params of one feature ("all": every one)
niveleer-cli report live print                      # plates, places, mass, filament; also check, render, publish
niveleer-cli live view --options '{"view":"iso","mode":"print"}'   # camera; model, print or render view
niveleer-cli live screenshot shot.png               # the view as the user sees it
niveleer-cli live select --options '{"refs":["f1|f1:zmax"]}'   # point at something
niveleer-cli live status                            # what is open, the selection
niveleer-cli export part.mdl part.stl
niveleer-cli mcp [part.mdl]                         # MCP server (default document optional)
```

Exit codes: 0 ok, 1 usage, 2 the tool failed (the JSON says why).

### MCP tools

`guide`, `types`, `status`, `inspect`, `report`, `apply`, `render`, `select`,
`view`, `screenshot`, `export`. Each takes an optional `document` (a file path); without
it the tools work on the open window. `apply` creates the file when it does not
exist yet.

## Edits

```json
{"ops": [
  {"op": "parameter", "name": "t", "expression": "4 mm"},
  {"op": "add", "type": "box", "as": "plate",
   "params": {"width": "60 mm", "depth": "40 mm", "height": "t"}},
  {"op": "add", "type": "hole", "params": {"center": ["30 mm", "20 mm", "t"],
   "diameter": "6 mm", "depth": "t + 1 mm"}},
  {"op": "add", "type": "fillet", "params": {"edges": "@edges(${plate}, z)", "radius": "3 mm"}}
]}
```

- Ops: `add`, `edit` (merges params), `remove`, `suppress`, `unsuppress`,
  `rename`, `move`, `marker`, `sketch`, `parameter`, `rename_parameter`,
  `remove_parameter`, and the property ops below.
- `"as"` names a new feature; later ops write `${name}` for its id.
- Missing params take the defaults from the feature's description (`types`).
- **All or nothing.** When an op is malformed, or a feature that the batch
  touched fails to compute, nothing is changed; the answer gives `error` and
  `failedOp`. `"keepErrors": true` keeps such edits; `"dryRun": true` only reports.

### Properties of existing objects

The same `apply` changes everything else a design keeps, so *"name the bodies"*
or *"make the lid red and put it on the second plate"* is one batch and one undo step:

```json
{"ops": [
  {"op": "body", "body": "f1", "name": "Base", "color": "#2c3e50"},
  {"op": "body", "body": "f3", "name": "Lid", "color": "#c0392b", "material": "steel"},
  {"op": "place", "body": "Lid", "plate": 2, "face": "@face(Lid, +z)"}
]}
```

| Op | Changes |
|---|---|
| `body` | `name` (null: the automatic one), `color` (3D view, render pictures, print view, 3MF), `material` (render pictures, in the body's colour; metals keep their own), `visible`; `"look": null` clears all looks |
| `visibility` | `show`, `hide`, `only`: bodies, sketches, planes, or `"all"` |
| `face` | `color` and `texture` {`pattern`, `scale`, `depth`, `rotation`, `seed`, `invert`, `image`} of `faces` |
| `print` | `printer`, `material`, `process`, `spacing`, `margin`, `overhangAngle`, `defaultRest` |
| `place` | one body on the bed: `plate` (from 1), `x`, `y`, `rest` or `face`, `rotation`, `pinned`, `excluded` |
| `arrange` | spreads the parts over the plates (`unpin`, `rotate`) |
| `check_settings` | thresholds and switches of the print check |
| `render` | `scene`, `light`, `lightTurn`, `brightness`, `floor`, `references`, `edges`, `quality`, and how the model stands: `side`, `turn`, `shift` |
| `publish` | the listing: `title`, `summary`, `description`, `tags`, `addTags`, `removeTags`, `category`, `license`, `author`, `print`, `variants`, `sources`, `target`, ... |
| `customize` | which parameters the Customize window shows, their range and label |
| `sketch` | `set` dimensions, points and radii by id, `add` and `remove` items |
| `rename_parameter` | the name of a parameter and all its uses |

- A body is given by id, `${alias}` (also one made earlier in the batch), name,
  a list, or `"all"`; `null` clears a value.
- A wrong name, colour or key is refused with the list of what is valid.
- `inspect` shows names, colours, materials, hidden bodies and plates only where
  they are set; `report` gives the details: `print`, `check`, `render`, `publish`
  (`"choices": true` adds the valid names).
- What is hidden is saved with the design, so files know it too. In the window
  the eye in the browser is not an undo step, but an assistant's change is.
- Print time is not estimated: it depends on the slicer's speeds.

Selectors, resolved on the geometry as it is when the op runs:

| Selector | Gives |
|---|---|
| `@profiles(sk)`, `@profiles(sk, largest\|smallest\|<curve>)` | closed regions of a sketch |
| `@faces(b, +z)` / `@faces(b, all\|plane\|cylinder\|round)` | faces of a body |
| `@face(b, +z)` | the outermost flat face facing +Z (the top) |
| `@edges(b, z)` / `@edges(b, x\|y\|line\|circle\|all)` | edges (seams left out) |
| `@edges(b, +z)` | the edges of the top face |
| `@selection`, `@selection(faces\|edges\|bodies\|profiles)` | what the user picked (window only) |

`niveleer-cli guide` prints the full guide: references, the sketch format and
good practice.

## For developers

- `libs/assist` holds everything, without Qt: the catalogue
  (`builtin_descriptors.cpp` describes the built-in features; generators and
  plugins describe theirs with `CommandDescriptor`), batches and selectors
  (`ops.cpp`), reports (`inspect.cpp`), the software renderer (`render.cpp`),
  the tools and MCP (`tools.cpp`), names, visibility, sketch and parameter
  edits (`properties.cpp`) and the live link (`live.cpp`).
- `libs/assist_settings` adds the ops and reports that need the print, mesh,
  analysis and publish libraries, through `Extension` (`extension.h`). A new
  op: write a handler that takes an `OpContext`, check its keys with
  `checkKeys`, and describe it in the guide (`catalog.cpp`) and here.
- A new feature type needs a descriptor; the test
  *"every feature type an assistant can meet is described"* fails otherwise.
- The window side is `app/src/main_window_assistant.cpp`: requests run on the
  GUI thread, edits go through the undo stack.
- `NIVELEER_LIVE` overrides the link's pipe or socket name (tests use it).
- The chat: `libs/assist/include/modeler/assist/chat.h` is one interface over the clients'
  protocols (`chat_claude.cpp`, `chat_acp.cpp`, `chat_codex.cpp`) and holds the permission
  policy; folders and command lines are in `client_context.cpp`. Neither uses Qt; the tests
  replay recorded sessions from `tests/assist/transcripts`. In the window: `app/src/ai_client.cpp`
  (the process), `ai_chat.cpp` (the panel), `ai_text.cpp` (formatted messages),
  `ai_settings.cpp`, `ai_window.cpp` (the main window's side and the self-test).
- The self-test (`scripts/smoke.sh both <dir> ai`) talks to `niveleer-cli fake-chat`, which
  plays Claude Code without an account. `NIVELEER_SMOKE_AI_CLIENT=claude|opencode` (and
  `NIVELEER_SMOKE_AI_MODEL`) runs a short talk with the real program on your account instead.
