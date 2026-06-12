import style
import banner
import status

# Prefix each line of text with the given prefix string.
# Handles multi-line text (containing \n) so all lines get consistent indentation.
function _PrefixLines(text, prefix) {
    lines = text.split("\n")
    result = ""
    i = 0
    while i < lines.len {
        result = result + prefix + lines[i]
        if i < lines.len - 1 {
            result = result + "\n"
        }
        i = i + 1
    }
    return result
}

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
        style.PrintBold(style.C_BRAND, _TEXT[r])
        <: style.CLEAR_EOL + "\n"
    }
}

function PrintInputBox() {
    w = status.GetTermWidth()
    if status.CheckResize() {
        <: style.CURSOR_SAVE
        <: style.CURSOR_HOME
        PrintBanner()
        <: style.CURSOR_RESTORE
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
}

function PrintUserPrompt() {
    style.PrintBold(style.C_TEXT, "> ")
}

function PrintAssistant(text) {
    <: "\n"
    lines = text.split("\n")
    firstPrefix = style.BOLD + style.C_ASSIST + "  " + style.S_CIRCLE + " "
    contPrefix = "    "
    i = 0
    while i < lines.len {
        if i == 0 {
            <: firstPrefix + lines[i] + style.RESET + "\n"
        } else {
            <: style.C_ASSIST + contPrefix + lines[i] + style.RESET + "\n"
        }
        i = i + 1
    }
}

function PrintThought(text) {
    if text.len > 0 {
        prefix = style.DIM + style.C_DIM + "  " + style.S_BAR + " "
        formatted = _PrefixLines(text, prefix) + style.RESET + "\n"
        if status.IsRunning() {
            status.Log(formatted)
        } else {
            <: formatted
        }
    }
}

function PrintAction(name, arg) {
    prefix = style.BOLD + style.C_WARN + "  " + style.S_TRIANGLE + " action: "
    formatted = prefix + name + "[" + arg + "]" + style.RESET + "\n"
    if status.IsRunning() {
        status.Log(formatted)
    } else {
        <: formatted
    }
}

function PrintObservation(text) {
    prefix = style.DIM + style.C_DIM + "  " + style.S_BAR + " "
    formatted = _PrefixLines(text, prefix) + style.RESET + "\n"
    if status.IsRunning() {
        status.Log(formatted)
    } else {
        <: formatted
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

# Register the resize callback for terminal resize during agent execution.
# On resize, redraws banner and the current user query, then the input box
# will be redrawn by the REPL loop on the next iteration.
function _onResizeRedraw() {
    PrintBanner()
    query = status.GetUserQuery()
    if query.len > 0 {
        <: "\n"
        style.PrintBold(style.C_TEXT, "> ")
        <: query + "\n"
    }
    <: "\n"
}
status.SetResizeCallback(_onResizeRedraw)