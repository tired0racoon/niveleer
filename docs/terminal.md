# Terminal widget

`TerminalView` (`app/src/terminal/terminal_view.h`) is a terminal emulator widget: it
runs a program in a pseudo terminal and draws its screen. The AI console dock uses it
to run command-line assistants inside Niveleer; any other panel can use it the same way.

```cpp
auto* term = new modeler::app::TerminalView(parent);
QString error;
if (!term->start("cmd", {}, workDir, QProcessEnvironment::systemEnvironment(), &error))
    showError(error);
connect(term, &TerminalView::finished, this, [](int exitCode) { /* ... */ });
term->sendText("dir\n");   // like a paste (bracketed when the program asked for it)
```

## Parts

| File | What it does |
|---|---|
| `terminal_view.{h,cpp}` | The widget: painting, keyboard, mouse, selection, scrollbar, IME, zoom, theme colours |
| `terminal_screen.{h,cpp}` | The terminal model: libvterm's screen plus a scrollback buffer, colour palette and key encoding. No widget and no process, so tests feed escape sequences into it directly |
| `pty.h`, `pty_common.cpp` | Pseudo terminal interface and `findProgram` (PATH, and PATHEXT on Windows) |
| `pty_win.cpp` | Windows: ConPTY (`CreatePseudoConsole`, Windows 10 1809 or later) |
| `pty_unix.cpp` | Linux and macOS: `forkpty` |
| `terminal_smoke.cpp` | Steps of `niveleer --smoke-test` |
| `third_party/libvterm` | libvterm 0.3.3, the escape-sequence parser and screen model |

The library target is `modeler_terminal` (`Modeler::terminal`); the app and
`tests/terminal` both link it.

### Data flow

1. The pty collects the program's output. On Windows a reader thread drains the
   ConPTY output pipe into a buffer and posts one queued `dataAvailable()` per batch;
   on Unix a `QSocketNotifier` on the master side does the same on the GUI thread.
2. `TerminalView` appends the bytes to a queue and feeds libvterm for at most 12 ms
   per event-loop turn (in 16 KB slices), so a flood of output (a 10 MB listing) never
   freezes the window: the rest continues on the next turn.
3. libvterm reports damaged rows; the view merges them and repaints about 80 times a
   second at most, only the damaged rows unless the view scrolled.
4. Keys are encoded by libvterm (arrows, Home/End, PgUp/PgDn, F1–F35 with modifiers,
   application cursor mode) or by the view (Enter, Backspace, Esc, Ctrl+letter,
   Alt prefix) and written to the pty. Mouse reporting goes through libvterm when the
   program asked for it.

### Windows details

- The program runs in a job object with "kill on close", so `terminate()` and closing
  the widget also end the programs it started (a CLI that started node, for example).
- `terminate()` first closes the pseudo console, which sends `CTRL_CLOSE_EVENT`; after
  a grace time (1.5 s) the job is terminated.
- When the program exits, the waiter thread lets the console flush its last output
  (it waits until the pipe has been quiet for 120 ms, at most one second), closes the
  console, joins the reader and then posts `finished()`.
- `.cmd` and `.bat` files (npm installs command-line tools as `.cmd` shims) run through
  `cmd.exe /d /s /c`. Other programs get a command line quoted by the C runtime rules.
- The child gets no inherited standard handles; otherwise a program started by a
  process with redirected output (a test runner) would write there and not to the
  console.
- ConPTY handles the alternate screen itself: full-screen programs are drawn on the
  normal screen, so `altScreen()` stays false on Windows.

### Unix details

- `forkpty` makes the child a session leader with the pty as its controlling
  terminal. Everything the child needs is prepared before `fork`.
- A resize sets `TIOCSWINSZ`; the kernel sends `SIGWINCH`.
- `terminate()` sends `SIGHUP` to the process group, then `SIGKILL` after the grace
  time. The widget's destructor waits at most 300 ms before `SIGKILL` and reaps the
  child, so no zombie is left.
- `TERM=xterm-256color` and `COLORTERM=truecolor` are set for the child (also on Windows).

## Behaviour

- Colours: 16 colours tuned per theme (readable on light and dark backgrounds), the
  xterm 256-colour cube and greys, true colour. Default foreground and background come
  from the widget palette (`Text`, `Base`), so the terminal follows the application
  theme; a palette change recolours the screen and the scrollback.
- Bold, italic, underline, strikethrough, inverse, concealed; wide characters (CJK,
  emoji through font fallback) take two cells; combining marks stay with their base.
- Cursor: block, underline or bar, blinking when the program asks; a hollow block when
  the widget has no focus.
- Scrollback: 10 000 lines, wheel, scrollbar, Shift+PgUp/PgDn. Long lines reflow on
  resize. Wheel over a full-screen program sends arrow keys, or mouse wheel events
  when the program enabled the mouse.
- Selection with the mouse (double click selects a word, Shift+click extends); copy
  with Ctrl+Shift+C or the context menu. Ctrl+C always goes to the program.
- Paste: Ctrl+Shift+V, Ctrl+V, Shift+Insert, middle click; bracketed paste when the
  program enabled it. Line breaks are sent as Enter (CR).
- Shift+Enter is sent as Alt+Enter (ESC CR), the "new line" key of chat-style CLIs.
- Links: Ctrl+click opens `http(s)://`, `ftp://` and `file://` links, also wrapped
  ones; the context menu has Open Link and Copy Link.
- Text size: Ctrl+wheel, or Larger/Smaller Text in the context menu;
  `setFontPointSize()` from code.
- IME: the preedit text is drawn at the cursor; committed text goes to the program.
- Window title (OSC 0/2) arrives as `titleChanged()`.
- While the terminal has the keyboard, application shortcuts do not fire (except
  Ctrl+Tab); Tab goes to the program.

## Tests

- `tests/terminal` (`modeler_terminal_tests`): the model without a process (colours,
  attributes, wide characters, scrollback, reflow, alternate screen, title, key
  encoding, bracketed paste, a 2 MB flood), real programs in the pty (`cmd /c` on
  Windows, `/bin/sh -c` elsewhere: output, exit code, Unicode, colours, terminal size
  and resize, interactive input, terminate, destruction while running, 3000 lines of
  fast output, `findProgram` including a `.cmd` shim), and the widget itself.
- `niveleer --smoke-test` runs a colour demo in a `TerminalView` (screenshot
  `terminal-light.png` or `terminal-dark.png` with `MODELER_SMOKE_SHOTS`) and an
  interactive shell that takes a typed command and exits.
- A hidden manual harness runs any program and prints its screen:

  ```bat
  set NIVELEER_TERMINAL_TRY=powershell -NoLogo
  set NIVELEER_TERMINAL_KEYS=Get-Date^|
  build\windows-msvc\bin\modeler_terminal_tests.exe "[.manual]"
  ```

  `|` in `NIVELEER_TERMINAL_KEYS` is Enter; `NIVELEER_TERMINAL_SECONDS` sets the pause.

### Manual checklist

Run each in a `TerminalView` (the AI console, or the harness above) and check:

- [ ] `cmd` and `powershell` (Windows), `bash` or `zsh` (Linux, macOS): prompt, typing,
      history with the arrows, Tab completion, Ctrl+C interrupts `ping -t` / `sleep 100`.
- [ ] `claude`, `codex`, `opencode` if installed: the start screen draws without
      gaps, typing and Enter work, Shift+Enter makes a new line, Esc and Ctrl+C work,
      the window can be resized while it runs, scrolling back works, links open with
      Ctrl+click, a long paste arrives in one piece.
- [ ] Colours readable in the light and in the dark theme; switching the theme while a
      program runs recolours the terminal.
- [ ] `type` / `cat` of a large file: the window stays responsive, the end of the file
      is shown, Ctrl+C stops it.
- [ ] Japanese or Chinese text and emoji line up (two cells each); an IME types into
      the program.
- [ ] Closing the widget while a program runs leaves no process behind (Task Manager,
      `ps`).

Checked on Windows 10 (19045): `cmd`, `powershell` and `opencode` through the harness
(opencode's start screen draws completely). Linux and macOS are built and tested only
by CI.

## libvterm

libvterm (https://launchpad.net/libvterm) by Paul Evans, MIT licence, is vendored
unchanged from the official 0.3.3 release in `third_party/libvterm`: `include/`, `src/`
(with the encoding tables `src/encoding/*.inc` from the release) and `LICENSE`. It is
built as the static C library `niveleer_vterm` by `third_party/libvterm/CMakeLists.txt`
(MSVC, GCC, Clang). The licence text is installed with the packages as
`licenses/libvterm-LICENSE.txt` and listed in `THIRD_PARTY_LICENSES.md`.

No code from GPL terminal emulators is used; the widget, the pty back ends and the
key handling are written for Niveleer.
