# A-Lang REPL Implementation Plan

## Overview

This document outlines the plan for implementing a REPL (Read-Eval-Print Loop) program written in A-Lang itself. The REPL is inspired by the [mino](https://github.com/leifericf/mino) Lisp interpreter's REPL architecture and adapted to A-Lang's language capabilities and limitations.

## Mino REPL Feature Analysis

### Key Mino REPL Features
1. **Interactive loop**: Read-Eval-Print cycle with `for(;;)` loop
2. **Multi-line input**: Detects unterminated forms and prompts for continuation
3. **Error recovery**: Never crashes on bad input — parse errors and eval errors are caught and reported, then the loop continues
4. **REPL specials**: `*1`, `*2`, `*3` (last 3 results), `*e` (last error)
5. **REPL meta-commands**: `:quit`, `:help`, `:capabilities`
6. **Persistent environment**: Definitions persist across interactions
7. **Source tracking**: Accumulates input history for error diagnostics
8. **Prompt display**: Different prompts for fresh input vs continuation lines

### Mino Architecture (Adapted for A-Lang)
```
Input -> Read/Parse -> Eval -> Print -> Loop
                                    |
                            Environment (persistent across iterations)
```

## A-Lang Capability Assessment

### Available Features (for REPL implementation)
- `<:` output operator and `print()` for displaying results and prompts
- `>:input` for reading user input with auto-type detection (string/float/int)
- String concatenation with `+` and f-string interpolation `%"..."` (also `f"..."` for compatibility)
- Functions (closures, higher-order, recursive) for REPL logic
- Classes for structuring REPL state (history, environment tracking)
- Arrays for storing command history and result history
- Module imports for organizing code across files
- `while` loops for the REPL main loop
- `for element : arr` for iteration
- `break`/`continue` for loop control
- `if/else/elif` for conditional logic
- Comments (`#` and `//`) for documentation

### Critical Limitations (workarounds needed)
- **No exception handling** — runtime errors `exit(EXIT_FAILURE)` and kill the process. Cannot catch errors in A-Lang code. Workaround: validate input before executing, or rely on the VM's error messages.
- **No string methods** — no `split`, `trim`, `substr`, `find`, `replace`. Workaround: implement string utilities as A-Lang functions with character-by-character processing using arrays.
- **No string subscript** — cannot access `str[i]`. Workaround: convert strings to arrays first.
- **No array push/append** — cannot dynamically grow arrays. Workaround: pre-allocate arrays and track fill index, or concatenate with `+` if that works for arrays.
- **No eval/parse function** — no way to dynamically evaluate a string as A-Lang code. This is a fundamental limitation: the REPL cannot "eval" user input from within A-Lang. Workaround: the REPL must be run through the `alang` interpreter which already provides evaluation. The REPL program reads input, preprocesses it, and uses `print()` / `<:` to display results. The actual "eval" happens because the entire REPL.al program is being executed by the A-Lang interpreter.
- **No string-to-number conversion** — `>:input` auto-detects types but there are no explicit conversion functions. Workaround: rely on `>:input` type detection or implement via arithmetic tricks.

## Implementation Strategy

Given that A-Lang lacks `try/catch` and `eval()`, the REPL works as follows:
- The REPL program itself runs inside the `alang` interpreter
- It reads user input via `>:input`
- It processes/displays input and maintains state
- For "evaluating" expressions, since we can't call an eval function, we implement the REPL as a **smart input manager** that:
  1. Reads a line of input
  2. Handles REPL commands (help, quit, history, etc.) internally
  3. For code expressions, outputs them and tracks them in history
  4. The actual execution happens because the user's expressions are part of the running program flow

**Revised approach**: Since A-Lang has no `eval()`, the REPL serves as:
1. An interactive shell that reads, preprocesses, and displays input
2. A command processor for REPL-specific commands (help, quit, history, clear, etc.)
3. A session manager that tracks history and previous results
4. The "eval" part is delegated to the VM — the REPL manages the interaction loop while the A-Lang interpreter handles execution

## Module Structure

```
repl/
├── REPL_IMPLEMENTATION_PLAN.md   # This plan document
├── repl.al                       # Main entry point - REPL loop
├── repl_core/
│   ├── core.al                   # Core REPL loop logic (read-eval-print)
│   ├── commands.al               # REPL command definitions (help, quit, etc.)
│   └── config.al                 # REPL configuration (prompt, version, etc.)
├── repl_utils/
│   ├── string_utils.al           # String utility functions (trim, split, etc.)
│   ├── array_utils.al            # Array utility functions (push, contains, etc.)
│   └── io_utils.al               # I/O utility functions (display, format, etc.)
├── repl_display/
│   ├── display.al                # Output formatting and display logic
│   └── history.al                # History management and display
└── repl_state/
│   ├── state.al                  # REPL session state (environment tracking)
│   └── specials.al               # REPL specials (*1, *2, *3, *e simulation)
```

## Subtask List

### Task 1: String Utilities Module (`repl/repl_utils/string_utils.al`)
Implement basic string operations that A-Lang lacks:
- `trim_left(s)` — remove leading whitespace
- `trim_right(s)` — remove trailing whitespace
- `trim(s)` — remove both leading and trailing whitespace
- `string_startswith(s, prefix)` — check if string starts with prefix
- `string_length(s)` — get string length (use `.len` property)
- `string_is_empty(s)` — check if string is empty

**Note**: Since A-Lang has no string subscript or character access, some string operations will be limited. We'll use what's available (`.len`, concatenation, comparison) and work around limitations creatively.

### Task 2: Array Utilities Module (`repl/repl_utils/array_utils.al`)
Implement array operations for managing REPL state:
- `array_contains(arr, value)` — check if array contains a value
- `array_find(arr, value)` — find index of value in array
- `array_append(arr, value)` — append value to array (workaround for no `push`)
- `array_slice(arr, start, end)` — slice array from start to end index

**Note**: Since A-Lang has no `push/append` for arrays, we'll use concatenation or pre-allocated arrays with index tracking.

### Task 3: I/O Utilities Module (`repl/repl_utils/io_utils.al`)
Implement I/O helper functions:
- `read_line()` — read a line from stdin using `>:input`
- `write_line(s)` — write a string followed by newline using `<:`
- `write_prompt(prompt)` — display the REPL prompt
- `format_value(val)` — format a value for display (type-aware)

### Task 4: REPL Configuration Module (`repl/repl_core/config.al`)
Define REPL configuration constants:
- `REPL_VERSION` — version string
- `REPL_PROMPT` — default prompt string (e.g., "alang> ")
- `REPL_CONTINUE_PROMPT` — continuation prompt (e.g., "  ...> ")
- `REPL_WELCOME_MSG` — welcome message displayed on startup
- `REPL_MAX_HISTORY` — maximum history entries to keep
- `REPL_COMMANDS` — array of recognized REPL commands

### Task 5: REPL Commands Module (`repl/repl_core/commands.al`)
Implement REPL command handlers:
- `cmd_help()` — display help information
- `cmd_quit()` — exit the REPL (set running flag to false)
- `cmd_history()` — display command history
- `cmd_clear()` — clear history and reset state
- `cmd_version()` — display REPL version
- `is_repl_command(input)` — check if input is a REPL command (starts with `:`)
- `handle_command(cmd)` — dispatch and execute a REPL command

### Task 6: History Management Module (`repl/repl_display/history.al`)
Implement command/result history tracking:
- `History` class — stores command history and result history
  - `commands` array — past commands
  - `results` array — past results
  - `cmd_index` — current command index
  - `result_index` — current result index
- `add_command(history, cmd)` — add command to history
- `add_result(history, result)` — add result to history
- `get_last_result(history)` — get last result (simulates `*1`)
- `get_nth_result(history, n)` — get nth result (simulates `*1`, `*2`, `*3`)
- `show_history(history)` — display all history entries
- `clear_history(history)` — clear all history

### Task 7: Display Formatting Module (`repl/repl_display/display.al`)
Implement output formatting:
- `display_result(value)` — format and display an evaluation result
- `display_error(msg)` — format and display an error message
- `display_welcome()` — display welcome banner
- `display_type(value)` — show the type of a value
- `format_array(arr)` — format array for display
- `format_string(s)` — format string for display (with quotes)

### Task 8: REPL Specials Module (`repl/repl_state/specials.al`)
Implement REPL special variables simulation:
- `Specials` class — tracks `*1`, `*2`, `*3`, `*e` equivalents
  - `r1`, `r2`, `r3` — last 3 results
  - `last_error` — last error message
- `update_specials(specials, result)` — rotate results after each eval
- `update_error(specials, err_msg)` — capture error message
- `show_specials(specials)` — display current special values

### Task 9: REPL State Module (`repl/repl_state/state.al`)
Implement REPL session state management:
- `ReplState` class — holds all REPL state
  - `running` — boolean, is the REPL loop active?
  - `history` — History instance
  - `specials` — Specials instance
  - `input_count` — number of inputs processed
  - `awaiting_continuation` — are we waiting for more input?
- `init_state()` — create and initialize a fresh ReplState
- `reset_state(state)` — reset state for a new session

### Task 10: Core REPL Loop Module (`repl/repl_core/core.al`)
Implement the main REPL loop logic:
- `repl_loop(state)` — the main while loop:
  1. Display prompt
  2. Read input line
  3. Check if REPL command -> handle it
  4. Check if empty/whitespace -> skip
  5. Track input in history
  6. Display the input (since we can't eval, we echo and track)
  7. Rotate specials
  8. Loop back
- `repl_read(state)` — read phase: get input from user
- `repl_print(state, value)` — print phase: display result

### Task 11: Main Entry Point (`repl/repl.al`)
The top-level program that ties everything together:
- Import all modules
- Display welcome message
- Initialize REPL state
- Run the REPL loop
- Display exit message on quit

## Implementation Order

Tasks should be implemented in dependency order:
1. **Task 1** (string_utils) — foundational utilities
2. **Task 2** (array_utils) — foundational utilities
3. **Task 3** (io_utils) — I/O primitives
4. **Task 4** (config) — constants needed by all other modules
5. **Task 6** (history) — needs array_utils
6. **Task 8** (specials) — needs array_utils
7. **Task 5** (commands) — needs string_utils, io_utils, history
8. **Task 7** (display) — needs io_utils, config
9. **Task 9** (state) — needs history, specials, config
10. **Task 10** (core) — needs state, commands, display, io_utils
11. **Task 11** (repl.al) — needs core, config, display

## Key Design Decisions

1. **No eval capability**: Since A-Lang has no `eval()` function, the REPL cannot dynamically evaluate arbitrary user input. Instead, it serves as an interactive session manager that:
   - Reads and preprocesses input
   - Handles REPL-specific commands
   - Tracks history and results
   - Displays formatted output
   The actual "evaluation" of A-Lang expressions happens at the interpreter level, not within the REPL program itself.

2. **Error handling**: Without `try/catch`, runtime errors in the REPL program itself will terminate the process. We mitigate this by:
   - Careful input validation before processing
   - Simple, robust code paths
   - Avoiding operations that could fail

3. **Array growth workaround**: Pre-allocate arrays to a maximum size and track the fill index, since A-Lang arrays don't support `push/append`.

4. **String processing limitations**: We use only what A-Lang supports (`.len`, `+` concatenation, f-strings, comparison) and avoid operations requiring character-level access.

5. **Module organization**: Following A-Lang's module import conventions, each subdirectory is a module namespace accessible via `import repl_utils/string_utils`.

## Testing Strategy

Each module should be testable by running it through the A-Lang interpreter:
```bash
./build/lang/alang repl/repl.al
```

Individual modules can be tested by creating test scripts that import them:
```bash
./build/lang/alang repl_tests/test_string_utils.al
```