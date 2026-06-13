import ansi

function Apply(fg, bg, bold, dim) {
    result = ""
    if fg != void { result = result + fg }
    if bg != void { result = result + bg }
    if bold == true { result = result + ansi.BOLD }
    if dim == true { result = result + ansi.DIM }
    return result
}

function Wrap(text, style) {
    if style == void { return text }
    pre = Apply(style.get("fg"), style.get("bg"), style.get("bold"), style.get("dim"))
    if pre.len > 0 {
        return pre + text + ansi.RESET
    }
    return text
}
