import agent/core
import agent/ui
import agent/status
import agent/style
import agent/tui/tui
import agent/tui/input

function _replaceBoxWithUserInput(user) {
    <: style.CURSOR_UP1
    <: style.CURSOR_UP1
    <: style.CLEAR_LINE
    <: "\n"
    <: style.CLEAR_LINE
    ui.PrintUserPrompt()
    <: user + "\n"
    <: style.CLEAR_LINE
    <: "\n"
}

function main() {
    tui.Init()
    ui.PrintBanner()

    w = tui.GetWidth()

    messages = []
    messages.append({"role": "system", "content": core.SYSTEM_PROMPT})
    emptyCount = 0
    ui.PrintInputBox(tui.GetWidth())

    while true {
        try {
            tui.UpdateSize()
            w = tui.GetWidth()
            user = input.ReadLine(w - 4, 4)
        } catch e {
            <: "\n"
            tui.Cleanup()
            return
        }

        if user == void {
            <: "\n"
            tui.Cleanup()
            return
        }

        user = user.trim()
        if user.len == 0 {
            emptyCount = emptyCount + 1
            if emptyCount > 1 {
                <: "\n"
                tui.Cleanup()
                return
            }
            continue
        }
        emptyCount = 0

        if user == "quit" || user == "exit" {
            <: "\n"
            tui.Cleanup()
            return
        }

        if user == "/clear" {
            messages = []
            messages.append({"role": "system", "content": core.SYSTEM_PROMPT})
            ui.PrintClear()
            ui.PrintInputBox(tui.GetWidth())
            continue
        }

        if user == "/history" {
            ui.PrintHistory(messages)
            ui.PrintInputBox(tui.GetWidth())
            continue
        }

        _replaceBoxWithUserInput(user)

        messages.append({"role": "user", "content": user})

        tui.UpdateSize()
        tui.EnterContentMode()

        try {
            <: style.HIDE_CURSOR
            answerCo = co core.AgentTurn(messages, 8)
            spinCo = co status.SpinnerRun()
            answer = answerCo.result
            status.Stop()
            spinCo.result
            <: style.CLEAR_LINE
            <: "\n"
            <: style.SHOW_CURSOR
        } catch e {
            status.Stop()
            <: style.CLEAR_LINE
            <: "\n"
            <: style.SHOW_CURSOR
            <: style.C_WARN + e + style.RESET + chr(10)
            throw
        }

        tui.EnterInputMode()
        ui.PrintAssistant(answer)
        ui.PrintInputBox(tui.GetWidth())
    }
}

main()
