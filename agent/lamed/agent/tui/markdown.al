# Markdown parser for TUI rendering
# Produces token dicts from markdown text, with optional conceal mode
# that strips syntax markers (#, **, etc.) from rendered output

import ansi

# Token types: heading, paragraph, code_block, inline_code,
# unordered_list, ordered_list, blockquote, link, hr, bold_span, italic_span

function ParseMarkdown(text, conceal) {
    if conceal == void { conceal = true }
    if text == void { text = "" }
    lines = text.split("\n")
    tokens = []
    i = 0
    while i < lines.len {
        line = lines[i]
        # Empty line
        if line.len == 0 {
            i = i + 1
            continue
        }
        # Code block fence
        if line.startsWith("```") {
            lang = line.slice(3, line.len)
            content = ""
            i = i + 1
            while i < lines.len {
                if lines[i].startsWith("```") {
                    i = i + 1
                    break
                }
                content = content + lines[i] + "\n"
                i = i + 1
            }
            tokens.append({"type": "code_block", "lang": lang, "content": content})
            continue
        }
        # Heading
        if line.startsWith("#") {
            level = 0
            j = 0
            while j < line.len && line[j] == "#" {
                level = level + 1
                j = j + 1
            }
            headingText = line.slice(j, line.len).trim()
            tokens.append({"type": "heading", "level": level, "content": headingText, "raw": line})
            i = i + 1
            continue
        }
        # Horizontal rule
        stripped = line.trim()
        if stripped == "---" || stripped == "***" || stripped == "___" {
            if stripped.len >= 3 {
                tokens.append({"type": "hr"})
                i = i + 1
                continue
            }
        }
        # Blockquote
        if line.startsWith(">") {
            quoteText = line.slice(1, line.len).trim()
            tokens.append({"type": "blockquote", "content": quoteText})
            i = i + 1
            continue
        }
        # Unordered list
        if line.startsWith("- ") || line.startsWith("* ") || line.startsWith("+ ") {
            itemText = line.slice(2, line.len)
            tokens.append({"type": "unordered_list", "content": itemText})
            i = i + 1
            continue
        }
        # Ordered list
        dotPos = line.find(".")
        if dotPos > 0 && dotPos < 4 {
            prefix = line.slice(0, dotPos)
            allDigits = true
            k = 0
            while k < prefix.len {
                c = prefix[k]
                if c < "0" || c > "9" { allDigits = false }
                k = k + 1
            }
            if allDigits == true {
                itemText = line.slice(dotPos + 1, line.len).trim()
                tokens.append({"type": "ordered_list", "number": prefix, "content": itemText})
                i = i + 1
                continue
            }
        }
        # Paragraph (default)
        tokens.append({"type": "paragraph", "content": line})
        i = i + 1
    }
    return tokens
}

# Parse inline markup within a text string
# Returns list of {text, style} segments
function ParseInline(content) {
    if content == void { content = "" }
    segments = []
    pos = 0
    while pos < content.len {
        # Bold **text**
        if pos + 1 < content.len && content[pos] == "*" && content[pos + 1] == "*" {
            endPos = content.find("**", pos + 2)
            if endPos > pos {
                boldText = content.slice(pos + 2, endPos)
                segments.append({"text": boldText, "style": {"bold": true}})
                pos = endPos + 2
                continue
            }
        }
        # Italic *text* (single asterisk, not bold)
        if content[pos] == "*" && (pos == 0 || content[pos - 1] != "*") {
            endPos = content.find("*", pos + 1)
            if endPos > pos {
                italicText = content.slice(pos + 1, endPos)
                segments.append({"text": italicText, "style": {"italic": true}})
                pos = endPos + 1
                continue
            }
        }
        # Inline code `text`
        if content[pos] == "`" {
            endPos = content.find("`", pos + 1)
            if endPos > pos {
                codeText = content.slice(pos + 1, endPos)
                segments.append({"text": codeText, "style": {"fg": ansi.RGB(206, 145, 120), "bg": ansi.BGRGB(40, 40, 40)}})
                pos = endPos + 1
                continue
            }
        }
        # Link [text](url)
        if content[pos] == "[" {
            bracketEnd = content.find("]", pos + 1)
            if bracketEnd > pos && bracketEnd + 1 < content.len && content[bracketEnd + 1] == "(" {
                parenEnd = content.find(")", bracketEnd + 2)
                if parenEnd > bracketEnd {
                    linkText = content.slice(pos + 1, bracketEnd)
                    linkUrl = content.slice(bracketEnd + 2, parenEnd)
                    segments.append({"text": linkText, "style": {"fg": ansi.RGB(86, 156, 214), "underline": true}})
                    pos = parenEnd + 1
                    continue
                }
            }
        }
        # Plain character — accumulate into a segment
        plain = ""
        while pos < content.len {
            c = content[pos]
            # Stop if we hit an inline marker
            if c == "*" || c == "`" || c == "[" { break }
            plain = plain + c
            pos = pos + 1
        }
        if plain.len > 0 {
            segments.append({"text": plain, "style": {}})
        } else {
            # Skip unrecognized marker as plain char
            segments.append({"text": content[pos], "style": {}})
            pos = pos + 1
        }
    }
    return segments
}

# Heading style by level
function HeadingStyle(level) {
    if level == 1 { return {"bold": true, "fg": ansi.RGB(255, 255, 255)} }
    else if level == 2 { return {"bold": true, "fg": ansi.RGB(200, 200, 255)} }
    else if level == 3 { return {"bold": true, "fg": ansi.RGB(170, 200, 255)} }
    else if level == 4 { return {"bold": true, "fg": ansi.RGB(150, 180, 255)} }
    else if level == 5 { return {"dim": true, "fg": ansi.RGB(130, 160, 230)} }
    else { return {"dim": true, "fg": ansi.RGB(110, 140, 210)} }
}

# Measure how many output lines a markdown render will produce
function MeasureMarkdownHeight(content, width, conceal) {
    if content == void { return 0 }
    if width == void { width = 80 }
    tokens = ParseMarkdown(content, conceal)
    lineCount = 0
    for token : tokens {
        t = token["type"]
        if t == "heading" || t == "paragraph" || t == "blockquote" || t == "hr" {
            lineCount = lineCount + 1
        }
        else if t == "unordered_list" || t == "ordered_list" {
            lineCount = lineCount + 1
        }
        else if t == "code_block" {
            codeLines = token["content"].split("\n")
            # +2 for top/bottom border of code block
            lineCount = lineCount + codeLines.len + 2
        }
    }
    return lineCount
}
