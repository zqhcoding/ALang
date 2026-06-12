import style
import banner
import os
import status

function PrintBanner() {
    _data = banner.GetBannerData()
    _M = _data["matrix"]
    _TEXT = _data["text"]

    for r : range(3) {
        for p : range(9) {
            shadeIdx = _M[r][p]
            if shadeIdx > 0 {
                if shadeIdx == 1 { style.Print(style.C_BRAND, style.SH_LIGHT) }
                if shadeIdx == 2 { style.Print(style.C_BRAND, style.SH_MED) }
                if shadeIdx == 3 { style.Print(style.C_BRAND, style.SH_DARK) }
                if shadeIdx == 4 { style.Print(style.C_BRAND, style.SH_SOLID) }
            } else {
                <: " "
            }
        }
        <: "   "
        style.PrintBold(style.C_BRAND, _TEXT[r] + "\n")
    }
}

_lastWidth = 0

function GetTermWidth() {
    try {
        result = os.popen("tput cols", "r")
        w = result.trim()
        cols = int(w)
        if cols >= 40 { return cols }
    } catch e {}
    return 80
}

function PrintInputBox() {
    w = GetTermWidth()
    if w != _lastWidth {
        _lastWidth = w
        <: style.CLEAR_SCR
        PrintBanner()
    }
    inner = w - 2

    # Top border
    line = style.C_MUTED + style.B_TL
    i = 0
    while i < inner {
        line = line + style.B_H
        i = i + 1
    }
    line = line + style.B_TR + "\n"
    <: line

    # Content line: " > Ask anything..." = 18 visible chars
    <: style.C_MUTED + style.B_V + style.RESET + " "
    style.PrintBold(style.C_TEXT, "> ")
    style.PrintDim(style.C_DIM, "Ask anything...")
    # Pad to fill the inner width
    j = 18
    while j < inner {
        <: " "
        j = j + 1
    }
    <: style.C_MUTED + style.B_V + style.RESET + "\n"

    # Bottom border
    line = style.C_MUTED + style.B_BL
    k = 0
    while k < inner {
        line = line + style.B_H
        k = k + 1
    }
    line = line + style.B_BR + style.RESET + "\n"
    <: line

    # Move cursor back into the input box (│ > _│)
    <: style.CURSOR_UP
    <: style.CURSOR_FWD
    <: style.CLEAR_EOL
}

function PrintUserPrompt() {
    style.PrintBold(style.C_TEXT, "> ")
}

function PrintAssistant(text) {
    <: "\n"
    style.PrintBold(style.C_ASSIST, style.S_CIRCLE + " " + text + "\n")
}

function PrintThought(text) {
    if text.len > 0 {
        if status.IsRunning() {
            status.Log(style.DIM + style.C_DIM + "  " + style.S_BAR + " " + text + style.RESET + "\n")
        } else {
            style.PrintDim(style.C_DIM, "  " + style.S_BAR + " " + text + "\n")
        }
    }
}

function PrintAction(name, arg) {
    if status.IsRunning() {
        status.Log(style.BOLD + style.C_WARN + "  " + style.S_TRIANGLE + " action: " + name + "[" + arg + "]" + style.RESET + "\n")
    } else {
        style.PrintBold(style.C_WARN, "  " + style.S_TRIANGLE + " action: " + name + "[" + arg + "]\n")
    }
}

function PrintObservation(text) {
    if status.IsRunning() {
        status.Log(style.DIM + style.C_DIM + "  " + style.S_BAR + " " + text + style.RESET + "\n")
    } else {
        style.PrintDim(style.C_DIM, "  " + style.S_BAR + " " + text + "\n")
    }
}

function PrintNoAction() {
    style.Print(style.C_WARN, "  " + style.S_TRIANGLE + " (no action - using reply)\n")
}

function PrintMaxSteps() {
    style.Print(style.C_WARN, "  " + style.S_TRIANGLE + " stopped: max steps reached\n")
}

function PrintClear() {
    style.Print(style.C_MUTED, "(history cleared)\n")
}

function PrintHistory(messages) {
    i = 0
    for msg : messages {
        roleStr = msg["role"]
        contentStr = msg["content"].replace("\n", "\\n")
        if contentStr.len > 1000 {
            contentStr = contentStr.slice(0, 1000) + "..."
        }
        if roleStr == "user" {
            style.PrintBold(style.C_TEXT, %"[{i}] >  {contentStr}\n")
        } else if roleStr == "assistant" {
            style.PrintBold(style.C_ASSIST, %"[{i}] {style.S_CIRCLE}  {contentStr}\n")
        } else {
            style.PrintBold(style.C_MUTED, %"[{i}] {roleStr}: ")
            <: contentStr + "\n"
        }
        i += 1
    }
}