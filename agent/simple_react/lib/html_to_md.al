# HTML to Markdown converter - pure A-Lang, zero external dependencies
# Processes HTML strings into readable Markdown using iterative tag replacement.

function StripBlock(html, tagName) {
    result = ""
    openPrefix = "<" + tagName
    closeTag = "</" + tagName + ">"
    while true {
        startPos = html.find(openPrefix)
        if startPos == -1 { break }
        if startPos + openPrefix.len < html.len {
            nextChar = html[startPos + openPrefix.len]
            if nextChar != ' ' && nextChar != '>' && nextChar != '\n' && nextChar != '\t' && nextChar != '/' && nextChar != '\r' {
                result = result + html.slice(0, startPos + 1)
                html = html.slice(startPos + 1)
                continue
            }
        }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, endOpen + 1)
            html = html.slice(endOpen + 1)
            continue
        }
        result = result + html.slice(0, startPos)
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ConvertTagPair(html, tagName, prefix, suffix) {
    result = ""
    openPrefix = "<" + tagName
    closeTag = "</" + tagName + ">"
    while true {
        startPos = html.find(openPrefix)
        if startPos == -1 { break }
        if startPos + openPrefix.len < html.len {
            nextChar = html[startPos + openPrefix.len]
            if nextChar != ' ' && nextChar != '>' && nextChar != '\n' && nextChar != '\t' && nextChar != '/' && nextChar != '\r' {
                result = result + html.slice(0, startPos + 1)
                html = html.slice(startPos + 1)
                continue
            }
        }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, startPos + 1)
            html = html.slice(startPos + 1)
            continue
        }
        inner = html.slice(endOpen + 1, endClose)
        result = result + html.slice(0, startPos) + prefix + inner + suffix
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ConvertH(html) {
    i = 1
    while i <= 6 {
        prefix = ""
        j = 0
        while j < i {
            prefix = prefix + "#"
            j = j + 1
        }
        prefix = prefix + " "
        html = ConvertTagPair(html, "h" + i, prefix, "")
        i = i + 1
    }
    return html
}

function ConvertP(html) {
    return ConvertTagPair(html, "p", "", "\n\n")
}

function ConvertBr(html) {
    result = ""
    result = result + ReplaceSelfClosing(html, "<br", ">\n")
    return result
}

function ReplaceSelfClosing(html, openPrefix, replacement) {
    result = ""
    while true {
        startPos = html.find(openPrefix)
        if startPos == -1 { break }
        endTag = html.find(">", startPos)
        if endTag == -1 { break }
        result = result + html.slice(0, startPos) + replacement
        html = html.slice(endTag + 1)
    }
    return result + html
}

function ConvertHr(html) {
    result = ""
    while true {
        startPos = html.find("<hr")
        if startPos == -1 { break }
        endTag = html.find(">", startPos)
        if endTag == -1 { break }
        result = result + html.slice(0, startPos) + "\n---\n"
        html = html.slice(endTag + 1)
    }
    return result + html
}

function ConvertLinks(html) {
    result = ""
    openPrefix = "<a"
    closeTag = "</a>"
    while true {
        startPos = html.find(openPrefix)
        if startPos == -1 { break }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        tagContent = html.slice(startPos + 2, endOpen)
        href = ExtractAttr(tagContent, "href")
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, endOpen + 1)
            html = html.slice(endOpen + 1)
            continue
        }
        inner = html.slice(endOpen + 1, endClose)
        if href != void && href.len > 0 {
            replacement = "[" + inner + "](" + href + ")"
        } else {
            replacement = inner
        }
        result = result + html.slice(0, startPos) + replacement
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ExtractAttr(tagContent, attrName) {
    target = attrName + "="
    pos = tagContent.find(target)
    if pos == -1 { return void }
    valStart = pos + target.len
    if valStart >= tagContent.len { return "" }
    quote = tagContent[valStart]
    if quote == '"' || quote == "'" {
        valStart = valStart + 1
        valEnd = tagContent.find(quote, valStart)
        if valEnd == -1 { return tagContent.slice(valStart) }
        return tagContent.slice(valStart, valEnd)
    }
    valEnd = tagContent.find(" ", valStart)
    if valEnd == -1 { valEnd = tagContent.len }
    return tagContent.slice(valStart, valEnd)
}

function ConvertImages(html) {
    result = ""
    while true {
        startPos = html.find("<img")
        if startPos == -1 { break }
        endTag = html.find(">", startPos)
        if endTag == -1 { break }
        tagContent = html.slice(startPos + 4, endTag)
        alt = ExtractAttr(tagContent, "alt")
        src = ExtractAttr(tagContent, "src")
        if alt == void { alt = "" }
        if src == void { src = "" }
        result = result + html.slice(0, startPos) + "![" + alt + "](" + src + ")"
        html = html.slice(endTag + 1)
    }
    return result + html
}

function ConvertTagSimple(html, tagName, wrapper) {
    return ConvertTagPair(html, tagName, wrapper, wrapper)
}

function ConvertBold(html) {
    html = ConvertTagSimple(html, "b", "**")
    html = ConvertTagSimple(html, "strong", "**")
    return html
}

function ConvertItalic(html) {
    html = ConvertTagSimple(html, "i", "*")
    html = ConvertTagSimple(html, "em", "*")
    return html
}

function ConvertCode(html) {
    html = ConvertTagSimple(html, "code", "`")
    html = ConvertTagSimple(html, "tt", "`")
    return html
}

function ConvertPre(html) {
    return ConvertTagPair(html, "pre", "\n```\n", "\n```\n")
}

function ConvertBlockquote(html) {
    result = ""
    openPrefix = "<blockquote"
    closeTag = "</blockquote>"
    while true {
        startPos = html.find(openPrefix)
        if startPos == -1 { break }
        if startPos + openPrefix.len < html.len {
            nextChar = html[startPos + openPrefix.len]
            if nextChar != ' ' && nextChar != '>' && nextChar != '\n' && nextChar != '\t' && nextChar != '/' && nextChar != '\r' {
                result = result + html.slice(0, startPos + 1)
                html = html.slice(startPos + 1)
                continue
            }
        }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, startPos + 1)
            html = html.slice(startPos + 1)
            continue
        }
        inner = html.slice(endOpen + 1, endClose)
        lines = inner.split("\n")
        quoted = ""
        for line : lines {
            if quoted.len > 0 { quoted = quoted + "\n" }
            quoted = quoted + "> " + line
        }
        result = result + html.slice(0, startPos) + "\n" + quoted + "\n"
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ConvertLists(html) {
    html = ConvertOrderedList(html)
    html = ConvertUnorderedList(html)
    return html
}

function ConvertUnorderedList(html) {
    result = ""
    openTag = "<ul"
    closeTag = "</ul>"
    while true {
        startPos = html.find(openTag)
        if startPos == -1 { break }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, startPos + 1)
            html = html.slice(startPos + 1)
            continue
        }
        inner = html.slice(endOpen + 1, endClose)
        listMd = ProcessListItems(inner, "- ")
        result = result + html.slice(0, startPos) + "\n" + listMd + "\n"
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ConvertOrderedList(html) {
    result = ""
    openTag = "<ol"
    closeTag = "</ol>"
    while true {
        startPos = html.find(openTag)
        if startPos == -1 { break }
        endOpen = html.find(">", startPos)
        if endOpen == -1 { break }
        endClose = html.find(closeTag, endOpen + 1)
        if endClose == -1 {
            result = result + html.slice(0, startPos + 1)
            html = html.slice(startPos + 1)
            continue
        }
        inner = html.slice(endOpen + 1, endClose)
        listMd = ProcessListItems(inner, "1. ")
        result = result + html.slice(0, startPos) + "\n" + listMd + "\n"
        html = html.slice(endClose + closeTag.len)
    }
    return result + html
}

function ProcessListItems(html, prefix) {
    result = ""
    idx = 1
    while true {
        liStart = html.find("<li")
        if liStart == -1 { break }
        liEndOpen = html.find(">", liStart)
        if liEndOpen == -1 { break }
        liClose = "</li>"
        liEndClose = html.find(liClose, liEndOpen + 1)
        if liEndClose == -1 {
            result = result + html.slice(0, liStart)
            html = html.slice(liStart)
            continue
        }
        itemText = html.slice(liEndOpen + 1, liEndClose)
        if prefix == "- " {
            result = result + html.slice(0, liStart) + "- " + itemText + "\n"
        } else {
            result = result + html.slice(0, liStart) + prefix + itemText + "\n"
            idx = idx + 1
        }
        html = html.slice(liEndClose + liClose.len)
    }
    return result + html
}

function StripTags(html) {
    result = ""
    while true {
        tagStart = html.find("<")
        if tagStart == -1 { break }
        tagEnd = html.find(">", tagStart)
        if tagEnd == -1 { break }
        result = result + html.slice(0, tagStart)
        html = html.slice(tagEnd + 1)
    }
    return result + html
}

function DecodeEntities(html) {
    html = html.replace("&amp;", "&")
    html = html.replace("&lt;", "<")
    html = html.replace("&gt;", ">")
    html = html.replace("&quot;", "\"")
    html = html.replace("&#39;", "'")
    html = html.replace("&#x27;", "'")
    html = html.replace("&#x2F;", "/")
    html = html.replace("&nbsp;", " ")
    html = html.replace("&mdash;", "---")
    html = html.replace("&ndash;", "--")
    html = html.replace("&laquo;", "\"")
    html = html.replace("&raquo;", "\"")
    html = html.replace("&hellip;", "...")
    return html
}

function CleanWhitespace(html) {
    result = ""
    prevWasNewline = false
    i = 0
    while i < html.len {
        ch = html[i]
        if ch == '\r' {
            i = i + 1
            continue
        }
        if ch == '\n' {
            if not prevWasNewline {
                result = result + '\n'
                prevWasNewline = true
            }
            i = i + 1
            continue
        }
        if ch == ' ' || ch == '\t' {
            if not prevWasNewline {
                if result.len > 0 && result[result.len - 1] != ' ' {
                    result = result + ' '
                }
            }
            i = i + 1
            continue
        }
        result = result + ch
        prevWasNewline = false
        i = i + 1
    }
    return result
}

function TrimLines(html) {
    result = ""
    lines = html.split("\n")
    for line : lines {
        if result.len > 0 { result = result + "\n" }
        result = result + line.trim()
    }
    return result
}

function StripEmptyLines(html) {
    result = ""
    lines = html.split("\n")
    prevEmpty = false
    for line : lines {
        trimmed = line.trim()
        if trimmed.len == 0 {
            if not prevEmpty {
                if result.len > 0 { result = result + "\n" }
                prevEmpty = true
            }
            continue
        }
        if result.len > 0 { result = result + "\n" }
        result = result + line
        prevEmpty = false
    }
    return result
}

function ConvertHtml(html) {
    html = StripBlock(html, "script")
    html = StripBlock(html, "style")
    html = ConvertH(html)
    html = ConvertHr(html)
    html = ConvertBlockquote(html)
    html = ConvertPre(html)
    html = ConvertLists(html)
    html = ConvertP(html)
    html = ConvertBr(html)
    html = ConvertLinks(html)
    html = ConvertImages(html)
    html = ConvertBold(html)
    html = ConvertItalic(html)
    html = ConvertCode(html)
    html = StripTags(html)
    html = DecodeEntities(html)
    html = CleanWhitespace(html)
    html = TrimLines(html)
    html = StripEmptyLines(html)
    result = html.trim()
    if result.startsWith("\n") {
        result = result.slice(1)
    }
    if result.endsWith("\n") {
        result = result.slice(0, result.len - 1)
    }
    return result
}
