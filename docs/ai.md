# AI assistants

An AI assistant can build and change Niveleer designs: it reads the timeline,
applies edits, looks at pictures of the model and, in the open window, sees what
you have selected. Each of its edits in the window is one undo step named
"AI: ...", so you stay in control.

Two ways to connect, both served by `niveleer-cli`:

| | How | Best for |
|---|---|---|
| **CLI + skill** | The assistant runs `niveleer-cli` commands in a terminal; a skill file tells it how | Coding assistants with a shell (Claude Code and similar): the fewest tokens |
| **MCP** | `niveleer-cli mcp` is a Model Context Protocol server over stdio | Programs that only speak MCP |

Neither opens a network port. The open window listens on a named pipe (Windows)
or a Unix socket (Linux, macOS) that only your user account can open. Switch it
off in **Settings → AI Assistant…** or with the **AI: on** badge in the status bar.

## Set up

Open **Settings → AI Assistant…**. It shows the exact commands for your
installation, each with a **Copy** button:

- **Claude Code, as a skill (recommended):** click **Install the skill**. It
  writes `~/.claude/skills/niveleer-modeling/SKILL.md`, which teaches the
  assistant the commands below. The same works from a terminal:
  `niveleer-cli skill` (or `niveleer-cli skill <folder>` for another assistant).
- **Claude Code, as MCP:** `claude mcp add niveleer -- "<path>/niveleer-cli" mcp`
- **Other MCP programs:** add
  `{"mcpServers": {"niveleer": {"command": "<path>/niveleer-cli", "args": ["mcp"]}}}`

Then ask, for example: *"Make a 60×40 mm plate, 4 mm thick, with a 6 mm hole in
the middle and rounded corners"*, or select some edges and say *"round these by
2 mm"*.

## AI console in the window

You do not need a separate terminal: **View → AI Console** (or the **AI Console**
button on the Model toolbar, or **Open the AI Console** in **Settings → AI
Assistant…**) opens a panel with terminal tabs. Each tab runs a coding
assistant that already knows Niveleer and works with **this** window.

1. Click **+ New** (or a big button on the empty panel) and pick **Claude
   Code**, **Codex**, **opencode** or **Custom command…**. Programs that are not
   installed say so and open their official installation page instead.
   Niveleer does not include these programs and never reads or stores their
   sign-in: install one and sign in to it once in its own way.
2. Select a face, an edge or a body in the view and click **Ask About
   Selection** (also in the selection's right-click menu and the selection
   panel as **Ask AI**). The panel pastes a line such as
   `Selection: f1.b1|f1:zmax face (plane, +Z, area 1200 mm²). ` into the
   session; you only finish the question and press Enter. With no session
   running, the default assistant starts first.
3. **Restart** starts the tab again with fresh context (after you saved the
   design under a new name, say); **Stop** ends it; **A−/A+** change the text size.

**Mode** decides what the assistant learns when the session starts, per
program: **Skill + CLI** (default, the fewest tokens: it runs `niveleer-cli`
from its shell), **MCP tools**, or both. The default program, the modes and the
text size are remembered.

### What a session gets

Every session starts in its own folder: `%LOCALAPPDATA%\Niveleer\ai-sessions\<design>-<n>`
on Windows, `$XDG_STATE_HOME/niveleer/ai-sessions/<design>-<n>` (by default
`~/.local/state/...`) elsewhere. The panel writes into it:

| Program | Instructions | Skill (Skill mode) | MCP (MCP mode) | Started as |
|---|---|---|---|---|
| Claude Code | `CLAUDE.md` | `.claude/skills/niveleer-modeling/SKILL.md` | `.mcp.json`, and `.claude/settings.local.json` that approves that one server | `claude [--add-dir <design folder>]` |
| Codex | `AGENTS.md` | `.agents/skills/niveleer-modeling/SKILL.md` | settings for this run only (below) | `codex [-c ...]` |
| opencode | `AGENTS.md` | `.opencode/skills/niveleer-modeling/SKILL.md` | `opencode.json` with a local server | `opencode <session folder>` |
| Custom command | `AGENTS.md` | `.agents/skills/niveleer-modeling/SKILL.md` | `mcp.json` (`mcpServers` form) | the command as typed |

- The instructions say what Niveleer is, the open design's name and file, that
  `live` means this window, that units are millimetres, that each apply is an
  undo step named "AI: ...", and the safety rules: never delete or overwrite
  the user's files, ask before big changes.
- Nothing in your own settings changes: not `~/.claude`, not
  `~/.codex/config.toml`, not the global opencode settings. The files hold no
  secrets; the link name reaches the program through its environment.
- **Claude Code** finds `.mcp.json` in the folder it starts in. The design's
  folder is added with `--add-dir` when the design is saved, so the assistant
  may read files next to it; nothing requires it.
- **Codex** gets its MCP server as TOML values on the command line:
  `-c mcp_servers.niveleer.command='<cli>' -c mcp_servers.niveleer.args=['mcp']
  -c mcp_servers.niveleer.env={NIVELEER_LIVE='<link>'}` (Codex passes MCP
  servers only a few environment variables, so the link is given explicitly).
- **opencode** has two layouts of the MCP settings: `"mcp": {"servers":
  {"niveleer": {...}}}` in current releases (1.19 and later, checked with
  `opencode --version`) and `"mcp": {"niveleer": {..., "enabled": true}}` in
  older ones. The panel writes the one the installed version reads.
- **This window:** the session's environment has `NIVELEER_LIVE` set to this
  window's link. When this window serves the shared link, that is the one;
  when another Niveleer window already serves it, this window opens a private
  link for its console sessions only (`niveleer-live-<user>-<process id>`,
  open to your user account only). When AI assistants are switched off the
  panel offers to switch them on; until then `live` commands report that
  Niveleer does not listen.
- Session folders stay after the session ends (a client may keep its history
  by folder); delete `ai-sessions` whenever you like.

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
| `body` | `name` (null: the automatic one), `color` (3D view, 3MF), `material` (render pictures), `visible`; `"look": null` clears all looks |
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
- The AI console: session folders and command lines are made without Qt in
  `libs/assist/src/client_context.cpp` (tested in
  `tests/assist/test_client_context.cpp`); the panel is `app/src/ai_console.cpp`,
  on top of the terminal widget in `app/src/terminal`.
