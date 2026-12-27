# ALang REPL

`al` with no script argument boots this module from the install tree
(`bin/../lib/repl/`, installed by build.sh / build.ps1). The REPL is written
in ALang itself and driven entirely through the `eval()` builtin, which
keeps it aligned with the real compiler/VM: compile errors surface as
catchable `RuntimeError` values and every language evolution is immediately
available in the session.

## Layout

- `repl.al` - shipped entry point; `al` runs `import repl/repl; repl.Main()`.
- `repl_core/core.al` - the loop: editor-vs-`readLine` selection, statement
  accumulation, command dispatch, history persistence, capability probe.
- `repl_core/commands.al` - the `/`-command table (`/help`, `/quit`,
  `/history`, `/clear`, `/version`, `/about` and their short forms).
- `repl_core/config.al` - prompts, version, help text, history cap.
- `repl_edit/editor.al` - the raw-mode line editor (class `LineEditor`).
- `repl_edit/completion.al` - completion pools and column layout.
- `repl_edit/balance.al` - multi-line continuation scanner and the session
  name registry feeding completion.
- `repl_display/display.al` - welcome/exit banner, `repr()`-based result
  echo, error echo.

## Interactive behavior (tty stdin, non-Windows)

- Line editing: Left/Right/Home/End, Backspace/Delete, Ctrl-A/E/B/F/D/K/U/W,
  Ctrl-L redraw. Input is rune-granular, so multi-byte UTF-8 edits at
  character boundaries; malformed byte sequences are dropped whole.
- History: Up/Down walk the session history; a non-empty buffer turns the
  walk into a prefix search (modern Python behavior) and the draft buffer is
  restored when you walk past the newest entry. Accepted lines flush to
  `~/.al_repl_history` (override with `AL_REPL_HISTORY`) and load back at
  startup, capped at the newest 1000 entries. Piped sessions never read or
  write the file.
- Tab completion: keywords, builtin globals, `/` commands, and the names the
  session has defined. A unique candidate inserts in place; a shared prefix
  extends the word; otherwise the candidates print in columns below the
  prompt (readline behavior).
- Multi-line input: a statement left open (bracket/brace/parenthesis depth,
  an unterminated string including `"""`/`'''` blocks, or a trailing
  operator/comma/colon/dot) moves the prompt to `...> ` until the statement
  closes; Ctrl-C abandons the block. A line ending in an odd run of
  backslashes in plain code context is a shell-style explicit continuation:
  the backslash-newline pair is deleted and the next line joins directly
  before eval, so ALang source never sees a backslash. Inside a string or
  comment the run is content, not a request. REPL input convenience only -
  ALang source files have no backslash-continuation syntax.
- Ctrl-C aborts the current line (raw mode cleared ISIG, so it arrives as a
  byte, not a signal); Ctrl-D exits on an empty line and deletes forward
  otherwise. A typed `exit()` call still exits - `SystemExit` passes through
  the loop's catch.

## Non-interactive stdin (pipes, files, Windows)

The loop reads with `readLine()` and applies the identical eval semantics,
so suite tests and CI shapes stay byte-deterministic: no history file I/O,
no escape sequences. Windows keeps this path too (`setRawMode` exists there,
but console output has no guaranteed VT processing, so the escape-driven
editor would garble).

## Known limitations

- Pressing Escape alone blocks until the next keystroke (it is parsed as the
  start of an Alt chord; terminals emit arrow sequences atomically, so
  arrows never hit this).
- Display width is counted per rune, not per terminal cell: CJK text in the
  buffer renders one cell short during redraws of wrapped lines.
- Extremely long wrapped lines can reach the bottom of the screen where the
  scroll breaks the block-relative cursor math; the common one/two-row case
  is exact.
- Typed input that arrives while a statement is evaluating queues and is
  consumed by the next prompt read; there is no mid-eval interrupt.
