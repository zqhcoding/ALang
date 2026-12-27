#!al
# Core REPL loop logic.
# Interactive terminals (stdin is a tty, non-Windows) drive the raw-mode line
# editor: history navigation with the arrow keys, cursor editing, Tab
# completion, and multi-line statement continuation. Every other stdin shape
# (pipes, redirected files, Windows consoles) keeps the plain readLine loop
# with identical eval semantics, which is also the contract the suite tests
# exercise. Evaluation always goes through eval(), so compile errors surface
# as catchable RuntimeError values and the loop survives any bad input.

import config as cfg
import commands as cmd
import ../repl_display/display as disp
import ../repl_edit/editor as edit
import ../repl_edit/balance as bal
import ../repl_edit/completion as comp
import os
import fs
import sys

replRunning = true
replHistory = []
replR1 = ""
replR2 = ""
replR3 = ""
replInputCount = 0
userNames = []

function ReplLoop() {
    # The loop mutates these module globals across iterations (the quit flag,
    # the display specials, the session-name registry); without extern the
    # stores would shadow them here and the helpers would read stale values.
    extern replRunning
    extern replHistory
    extern replR1
    extern replR2
    extern replR3
    extern replInputCount
    extern userNames
    replRunning = true
    replHistory = []
    replR1 = ""
    replR2 = ""
    replR3 = ""
    replInputCount = 0
    userNames = []

    disp.DisplayWelcome()

    # The whole loop is eval-driven, so the REPL is unusable when the
    # capability policy denies dynamic evaluation: refuse at startup with
    # guidance instead of failing on the first input.
    try {
        eval("1")
    } catch e {
        <: "al: the REPL requires dynamic evaluation, which the current capability policy denies.\n"
        <: "al: run plain `al` (ungated), or add --allow-eval under --permission; --no-eval forbids the REPL.\n"
        exit(1)
    }

    interactive = DetectInteractive()
    editor = void
    if interactive {
        setRawMode(true)
        replHistory = LoadHistory()
        editor = edit.LineEditor().Init(cfg.REPL_PROMPT, replHistory, TermCols())
    }

    pending = ""
    bsJoin = false
    while replRunning {
        prompt = cfg.REPL_PROMPT
        if pending.len > 0 || bsJoin {
            prompt = cfg.REPL_CONTINUE_PROMPT
        }
        kind = ""
        line = ""
        if interactive {
            editor.prompt = prompt
            res = editor.ReadLine()
            kind = res["kind"]
            line = res["line"]
        } else {
            <: prompt
            rawLine = readLine()
            if rawLine == void {
                break
            }
            line = rawLine
            if line.endsWith("\r\n") {
                line = line.slice(0, line.len - 2)
            } else if line.endsWith("\n") {
                line = line.slice(0, line.len - 1)
            }
            kind = "line"
        }

        if kind == "eof" {
            # Ctrl-D or a closed stdin: leave immediately, like every
            # mainstream REPL; a continuation block is abandoned with it.
            break
        }
        if kind == "interrupt" {
            if pending.len > 0 || bsJoin {
                pending = ""
                bsJoin = false
                <: "Continuation aborted.\n"
            }
            continue
        }
        if kind == "tab" {
            HandleTab(editor)
            continue
        }

        if cmd.IsReplCommand(line) {
            result = cmd.HandleCommand(line)
            if result == "quit" {
                replRunning = false
                break
            }
            if result == "clear" {
                # In-place clear so the editor's shared history reference
                # stays the same list.
                while replHistory.len > 0 {
                    replHistory.pop()
                }
                replR1 = ""
                replR2 = ""
                replR3 = ""
                replInputCount = 0
                userNames = []
                <: "History and state cleared.\n"
            }
            if result == "history" {
                ShowHistory()
            }
            if result == "specials" {
                ShowSpecials()
            }
            if result == "status" {
                ShowStatus()
            }
            continue
        }

        if line.len == 0 {
            continue
        }

        # Shell-style explicit continuation: a line ending in an odd run of
        # backslashes that sits in plain code context joins the next physical
        # line directly - the backslash-newline pair is deleted before eval,
        # so ALang source never sees a backslash. Inside a string or comment
        # the run is literal content, not a request. The rule lives in this
        # shared assembly step, so the raw-mode editor and the plain
        # readLine loop behave identically.
        sep = bsJoin ? "" : "\n"
        bsJoin = false
        joinLine = line
        run = bal.TrailingBackslashRun(line)
        if run > 0 && run % 2 == 1 {
            head = line.slice(0, line.len - run)
            probe = pending.len > 0 ? pending + sep + head : head
            if bal.EndsInCodeContext(probe) {
                joinLine = head
                bsJoin = true
            }
        }
        pending = pending.len > 0 ? pending + sep + joinLine : joinLine
        if bsJoin || bal.NeedsContinuation(pending) {
            continue
        }

        replInputCount += 1
        replR3 = replR2
        replR2 = replR1
        replR1 = pending

        if interactive {
            RememberHistory(line)
        }

        # The REPL must survive diagnostics: eval() converts compile/run
        # errors into a catchable RuntimeError, so a bad input prints and
        # the loop continues instead of killing the process. SystemExit
        # (a typed exit() call) passes through so exiting stays possible.
        try {
            result = eval(pending)
            disp.DisplayResult(result)
            bal.ScanUserNames(pending, userNames)
        } catch e : SystemExit {
            throw
        } catch e {
            disp.DisplayError(e.message)
        }
        pending = ""
    }

    if interactive {
        setRawMode(false)
    }
    disp.DisplayExit()
}

# The line editor takes over only when stdin is an interactive terminal the
# raw-mode layer supports: Windows console output has no guaranteed VT
# processing, so Windows keeps the readLine loop (see repl/README.md).
function DetectInteractive() {
    return os.isatty() && sys.platform != "windows"
}

function TermCols() {
    try {
        size = os.getTermSize()
        c = int(size["cols"])
        if c >= 10 {
            return c
        }
    } catch e {
    }
    return 80
}

function HandleTab(editor) {
    at = editor.WordAtCursor()
    if at["word"].len == 0 {
        return
    }
    extern userNames
    cands = comp.Candidates(at["word"], userNames)
    if cands.len == 1 {
        editor.ReplaceWord(at["start"], cands[0])
        editor.Render()
        return
    }
    if cands.len > 1 {
        insert = comp.CommonPrefix(cands, at["word"].len)
        editor.ReplaceWord(at["start"], insert)
        if insert.len > at["word"].len {
            editor.Render()
        } else {
            editor.NoteCandidates(comp.ColumnLines(cands, editor.cols))
        }
    }
}

# Session history feeds both the editor recall and /history; accepted lines
# append in place (list reference semantics) and flush straight to the
# history file so a later session recalls them.
function RememberHistory(line) {
    extern replHistory
    if line.len == 0 {
        return
    }
    if replHistory.len > 0 && replHistory[replHistory.len - 1] == line {
        return
    }
    replHistory.append(line)
    p = HistoryPath()
    if p != "" {
        try {
            fs.appendFile(p, line + "\n")
        } catch e {
        }
    }
}

# The history file lives next to the other shell histories. AL_REPL_HISTORY
# overrides it (tests use that to stay off the real home), and a missing
# home directory simply disables persistence.
function HistoryPath() {
    override = os.getEnv("AL_REPL_HISTORY", "")
    if override != "" {
        return override
    }
    home = os.getEnv("HOME", "")
    if home == "" {
        home = os.getEnv("USERPROFILE", "")
    }
    if home == "" {
        return ""
    }
    return home + "/.al_repl_history"
}

# Only the interactive path loads the file: piped sessions stay deterministic
# and never touch the user's history. Consecutive duplicates collapse, and
# the load keeps the newest REPL_MAX_HISTORY entries.
function LoadHistory() {
    p = HistoryPath()
    if p == "" || !fs.exists(p) {
        return []
    }
    try {
        content = fs.readFile(p)
        lines = []
        for ln : content.split("\n") {
            if ln.endsWith("\r") {
                ln = ln.slice(0, ln.len - 1)
            }
            if ln.len > 0 && (lines.len == 0 || lines[lines.len - 1] != ln) {
                lines.append(ln)
            }
        }
        if lines.len > cfg.REPL_MAX_HISTORY {
            lines = lines.slice(lines.len - cfg.REPL_MAX_HISTORY, lines.len)
        }
        return lines
    } catch e {
        return []
    }
}

function ShowHistory() {
    extern replHistory
    extern replInputCount
    <: %"=== Input History ({replHistory.len} entries) ===\n"
    i = 1
    for c : replHistory {
        <: %"  [{i}] {c}\n"
        i += 1
    }
}

function ShowSpecials() {
    extern replR1
    extern replR2
    extern replR3
    <: "REPL Special Variables (last three statements):\n"
    <: %"  *1 = {replR1}\n"
    <: %"  *2 = {replR2}\n"
    <: %"  *3 = {replR3}\n"
}

function ShowStatus() {
    extern replInputCount
    extern replHistory
    <: %"Statements processed: {replInputCount}\n"
    <: %"History entries: {replHistory.len}\n"
}
