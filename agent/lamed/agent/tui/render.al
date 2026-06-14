import ansi
import style
import layout
import net
import markdown as md
import code_tokenizer as ct

function _RenderText(w) {
    content = w["props"].get("content", "")
    if content.len == 0 { return }
    x = w["_x"]
    y = w["_y"]
    txtStyle = w["style"]
    styled = style.Wrap(content, txtStyle)
    <: ansi.CURSOR_POS(y, x) + styled
}

function _RepeatChar(ch, count) {
    result = ""
    i = 0
    while i < count {
        result = result + ch
        i = i + 1
    }
    return result
}

function _GetPadding(w) {
    return w["props"].get("padding", 0)
}

function _RenderBox(w) {
    x = w["_x"]
    y = w["_y"]
    wd = w["_width"]
    ht = w["_height"]
    if wd < 3 { wd = 3 }
    if ht < 1 { ht = 1 }

    hasBorder = w["props"].get("border", false)
    title = w["props"].get("title", "")

    if hasBorder == true {
        inner = wd - 2
        if title.len > 0 {
            titleStr = " " + title + " "
            titleLen = titleStr.len
            leftChars = (inner - titleLen) / 2
            rightChars = inner - leftChars - titleLen
            <: ansi.CURSOR_POS(y, x)
            <: ansi.B_TL + _RepeatChar(ansi.B_H, leftChars) + titleStr + _RepeatChar(ansi.B_H, rightChars) + ansi.B_TR + "\n"
        } else {
            <: ansi.CURSOR_POS(y, x)
            <: ansi.B_TL + _RepeatChar(ansi.B_H, inner) + ansi.B_TR + "\n"
        }

        bodyH = ht - 2
        line = 0
        while line < bodyH {
            <: ansi.CURSOR_POS(y + 1 + line, x)
            <: ansi.B_V + _RepeatChar(" ", inner) + ansi.B_V + "\n"
            line = line + 1
        }

        <: ansi.CURSOR_POS(y + ht - 1, x)
        <: ansi.B_BL + _RepeatChar(ansi.B_H, inner) + ansi.B_BR + "\n"
    }

    for child : w["children"] {
        _RenderWidget(child)
    }
}

function _RenderHLine(w) {
    x = w["_x"]
    y = w["_y"]
    wd = w["_width"]
    <: ansi.CURSOR_POS(y, x) + _RepeatChar(ansi.B_H, wd) + "\n"
}

function _RenderInput(w) {
    x = w["_x"]
    y = w["_y"]
    prompt = w["props"].get("prompt", "> ")
    maxW = w["props"].get("maxWidth", 0)

    <: ansi.CURSOR_POS(y, x)
    <: prompt
    value = readLine(maxW)
    if value != void {
        w["props"]["value"] = value
    }
}

function _RenderSpinner(w) {
    x = w["_x"]
    y = w["_y"]
    running = w["props"].get("running", false)
    if running == true {
        frames = w["props"].get("frames")
        if frames == void { frames = ansi.S_FRAMES }
        fr = w["props"].get("frameRate", 80)
        i = 0
        while running {
            f = frames[i % frames.len]
            <: ansi.CURSOR_POS(y, x) + ansi.CLEAR_LINE + f + " " + ansi.RESET
            i = i + 1
            net.sleep(fr)
            running = w["props"].get("running", false)
        }
        <: ansi.CURSOR_POS(y, x) + ansi.CLEAR_LINE
    }
}

function _RenderList(w) {
    x = w["_x"]
    y = w["_y"]
    items = w["props"].get("items", [])
    sel = w["props"].get("selectedIndex", 0)

    i = 0
    while i < items.len {
        line = items[i]
        if i == sel {
            <: ansi.CURSOR_POS(y + i, x) + "> " + line + " " + ansi.RESET + "\n"
        } else {
            <: ansi.CURSOR_POS(y + i, x) + "  " + line + " " + ansi.RESET + "\n"
        }
        i = i + 1
    }
}

function _RenderProgress(w) {
    x = w["_x"]
    y = w["_y"]
    val = w["props"].get("value", 0.0)
    wd = w["props"].get("width", 20)
    if val < 0.0 { val = 0.0 }
    if val > 1.0 { val = 1.0 }
    filled = val * wd
    empty = wd - filled

    bar = "[" + _RepeatChar(ansi.SH_SOLID, filled) + _RepeatChar(" ", empty) + "]"
    <: ansi.CURSOR_POS(y, x) + bar + "\n"
}

function _RenderScrollView(w) {
    scrollY = w["props"].get("scrollY", 0)
    for child : w["children"] {
        if child["_y"] + child["_height"] > scrollY && child["_y"] < scrollY + w["_height"] {
            _RenderWidget(child)
        }
    }
}

function _RenderTextNode(w) {
    x = w["_x"]
    y = w["_y"]
    parentStyle = w["style"]
    segments = w["props"].get("segments", [])
    result = ""
    for seg : segments {
        segStyle = style.MergeStyles(parentStyle, seg.get("style", {}))
        result = result + style.Wrap(seg.get("text", ""), segStyle)
    }
    if result.len > 0 {
        <: ansi.CURSOR_POS(y, x) + result
    }
}

function _RenderScrollBar(w) {
    direction = w["props"].get("direction", "vertical")
    viewportSize = w["props"].get("viewportSize", 0)
    totalSize = w["props"].get("totalSize", 0)
    scrollOffset = w["props"].get("scrollOffset", 0)

    if totalSize <= 0 || viewportSize <= 0 { return }
    if totalSize <= viewportSize { return }

    x = w["_x"]
    y = w["_y"]
    barStyle = w["style"]

    # Use float division for ratio calculations
    vpF = viewportSize * 1.0
    totalF = totalSize * 1.0
    offsetF = scrollOffset * 1.0

    if direction == "vertical" {
        trackLen = w["_height"]
        thumbRatio = vpF / totalF
        thumbSize = max(1, trackLen * thumbRatio)
        if thumbSize > trackLen { thumbSize = trackLen }
        scrollRange = totalF - vpF
        if scrollRange <= 0 { scrollRange = 1.0 }
        scrollRatio = offsetF / scrollRange
        thumbPos = scrollRatio * (trackLen - thumbSize)

        line = 0
        while line < trackLen {
            if line >= thumbPos && line < thumbPos + thumbSize {
                ch = ansi.SH_SOLID
            } else {
                ch = ansi.SH_LIGHT
            }
            <: ansi.CURSOR_POS(y + line, x) + style.Wrap(ch, barStyle)
            line = line + 1
        }
    } else {
        trackLen = w["_width"]
        thumbRatio = vpF / totalF
        thumbSize = max(1, trackLen * thumbRatio)
        if thumbSize > trackLen { thumbSize = trackLen }
        scrollRange = totalF - vpF
        if scrollRange <= 0 { scrollRange = 1.0 }
        scrollRatio = offsetF / scrollRange
        thumbPos = scrollRatio * (trackLen - thumbSize)

        col = 0
        result = ""
        while col < trackLen {
            if col >= thumbPos && col < thumbPos + thumbSize {
                result = result + ansi.SH_SOLID
            } else {
                result = result + ansi.SH_LIGHT
            }
            col = col + 1
        }
        <: ansi.CURSOR_POS(y, x) + style.Wrap(result, barStyle)
    }
}

function _RenderScrollBox(w) {
    x = w["_x"]
    y = w["_y"]
    wd = w["_width"]
    ht = w["_height"]
    scrollY = w["props"].get("scrollY", 0)
    showBar = w["props"].get("showScrollBar", true)
    barWidth = w["props"].get("scrollBarWidth", 1)
    hasBorder = w["props"].get("border", false)

    # Compute content area
    contentW = wd
    contentH = ht
    innerX = x
    innerY = y
    if hasBorder == true {
        contentW = wd - 2
        contentH = ht - 2
        innerX = x + 1
        innerY = y + 1
        # Draw border
        inner = contentW
        <: ansi.CURSOR_POS(y, x) + ansi.B_TL + _RepeatChar(ansi.B_H, inner) + ansi.B_TR + "\n"
        bodyH = contentH
        line = 0
        while line < bodyH {
            <: ansi.CURSOR_POS(y + 1 + line, x) + ansi.B_V + _RepeatChar(" ", inner) + ansi.B_V + "\n"
            line = line + 1
        }
        <: ansi.CURSOR_POS(y + ht - 1, x) + ansi.B_BL + _RepeatChar(ansi.B_H, inner) + ansi.B_BR + "\n"
    }

    if showBar == true {
        contentW = contentW - barWidth
    }

    # Calculate total content height from children
    totalContentH = 0
    for child : w["children"] {
        if child["_height"] != void {
            totalContentH = totalContentH + child["_height"]
        }
    }

    # Render children with viewport culling
    for child : w["children"] {
        childY = child["_y"]
        childH = child["_height"]
        # Check if child intersects the visible viewport
        visibleTop = scrollY
        visibleBot = scrollY + contentH
        if childY + childH > visibleTop && childY < visibleBot {
            # Adjust child position relative to viewport
            adjustedY = innerY + childY - scrollY
            if adjustedY < innerY { adjustedY = innerY }
            # Render child at adjusted position
            child["_y"] = adjustedY
            _RenderWidget(child)
            # Restore original position
            child["_y"] = childY
        }
    }

    # Render scroll bar on the right side
    if showBar == true && totalContentH > contentH {
        barX = innerX + contentW
        barY = innerY
        barDict = ScrollBar({
            "direction": "vertical",
            "viewportSize": contentH,
            "totalSize": totalContentH,
            "scrollOffset": scrollY
        }, w["style"])
        barDict["_x"] = barX
        barDict["_y"] = barY
        barDict["_width"] = barWidth
        barDict["_height"] = contentH
        _RenderScrollBar(barDict)
    }
}

function _RenderMarkdown(w) {
    x = w["_x"]
    y = w["_y"]
    content = w["props"].get("content", "")
    conceal = w["props"].get("conceal", true)
    if content.len == 0 { return }

    tokens = md.ParseMarkdown(content, conceal)
    lineIdx = 0
    for token : tokens {
        t = token["type"]
        if t == "heading" {
            level = token["level"]
            hs = md.HeadingStyle(level)
            text = token["content"]
            <: ansi.CURSOR_POS(y + lineIdx, x) + style.Wrap(text, hs) + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "paragraph" {
            segments = md.ParseInline(token["content"])
            result = ""
            for seg : segments {
                segStyle = style.MergeStyles(w["style"], seg.get("style", {}))
                result = result + style.Wrap(seg.get("text", ""), segStyle)
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + result + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "code_block" {
            lang = token.get("lang", "")
            codeContent = token.get("content", "")
            # Render code block with border
            innerW = w["_width"] - 2
            <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.DIM + ansi.B_TL + _RepeatChar(ansi.B_H, innerW) + ansi.B_TR + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
            # Render code lines with syntax highlighting
            codeLines = codeContent.split("\n")
            for codeLine : codeLines {
                if codeLine.len == 0 { continue }
                lineTokens = ct.TokenizeLine(codeLine, lang)
                renderedLine = ""
                for tok : lineTokens {
                    color = ct.TokenColor(tok["tokenType"])
                    if color.len > 0 {
                        renderedLine = renderedLine + color + tok["text"] + ansi.RESET
                    } else {
                        renderedLine = renderedLine + tok["text"]
                    }
                }
                <: ansi.CURSOR_POS(y + lineIdx, x + 1) + ansi.DIM + renderedLine + ansi.RESET + "\n"
                lineIdx = lineIdx + 1
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.DIM + ansi.B_BL + _RepeatChar(ansi.B_H, innerW) + ansi.B_BR + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "blockquote" {
            segments = md.ParseInline(token["content"])
            result = ""
            for seg : segments {
                result = result + seg.get("text", "")
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.DIM + ansi.B_V + " " + style.Wrap(result, {"dim": true}) + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "unordered_list" {
            segments = md.ParseInline(token["content"])
            result = ""
            for seg : segments {
                segStyle = style.MergeStyles(w["style"], seg.get("style", {}))
                result = result + style.Wrap(seg.get("text", ""), segStyle)
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.S_CIRCLE + " " + result + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "ordered_list" {
            number = token.get("number", "1")
            segments = md.ParseInline(token["content"])
            result = ""
            for seg : segments {
                segStyle = style.MergeStyles(w["style"], seg.get("style", {}))
                result = result + style.Wrap(seg.get("text", ""), segStyle)
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + number + ". " + result + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
        else if t == "hr" {
            <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.DIM + _RepeatChar(ansi.B_H, w["_width"]) + ansi.RESET + "\n"
            lineIdx = lineIdx + 1
        }
    }
}

function _RenderCode(w) {
    x = w["_x"]
    y = w["_y"]
    source = w["props"].get("source", "")
    language = w["props"].get("language", "")
    lineNums = w["props"].get("lineNumbers", true)

    if source.len == 0 { return }
    lines = source.split("\n")
    lineIdx = 0
    for line : lines {
        lineTokens = ct.TokenizeLine(line, language)
        prefix = ""
        if lineNums {
            numStr = (lineIdx + 1).toString()
            # Pad line number to 4 chars
            while numStr.len < 4 {
                numStr = " " + numStr
            }
            prefix = ansi.DIM + numStr + " " + ansi.RESET
        }
        renderedLine = ""
        for tok : lineTokens {
            color = ct.TokenColor(tok["tokenType"])
            if color.len > 0 {
                renderedLine = renderedLine + color + tok["text"] + ansi.RESET
            } else {
                renderedLine = renderedLine + tok["text"]
            }
        }
        <: ansi.CURSOR_POS(y + lineIdx, x) + prefix + renderedLine + ansi.CLEAR_EOL + "\n"
        lineIdx = lineIdx + 1
    }
}

function ComputeColWidths(headers, rows) {
    widths = []
    colCount = headers.len
    if colCount == 0 {
        if rows.len > 0 { colCount = rows[0].len }
    }
    if colCount == 0 { return widths }
    i = 0
    while i < colCount {
        maxW = 0
        if i < headers.len {
            hText = headers[i]
            if hText.len > maxW { maxW = hText.len }
        }
        for row : rows {
            if i < row.len {
                cellText = row[i]
                if cellText.len > maxW { maxW = cellText.len }
            }
        }
        widths.append(maxW)
        i = i + 1
    }
    return widths
}

function PadCell(text, width, align) {
    if text.len >= width { return text }
    pad = width - text.len
    if align == "center" {
        left = pad / 2
        right = pad - left
        return _RepeatChar(" ", left) + text + _RepeatChar(" ", right)
    }
    else if align == "right" {
        return _RepeatChar(" ", pad) + text
    }
    else {
        return text + _RepeatChar(" ", pad)
    }
}

function _RenderTextTable(w) {
    x = w["_x"]
    y = w["_y"]
    headers = w["props"].get("headers", [])
    rows = w["props"].get("rows", [])
    colWidths = w["props"].get("colWidths", [])
    hasBorder = w["props"].get("border", true)
    headerStyle = w["props"].get("headerStyle", {"bold": true})
    colAlign = w["props"].get("colAlign", [])

    # Compute column widths if not provided
    if colWidths.len == 0 {
        colWidths = ComputeColWidths(headers, rows)
    }

    colCount = colWidths.len
    if colCount == 0 { return }

    # Compute total table width
    totalW = 0
    for cw : colWidths { totalW = totalW + cw }
    if hasBorder {
        totalW = totalW + colCount + 1  # separators + borders
    }

    lineIdx = 0

    if hasBorder {
        # Top border
        topLine = ansi.B_TL
        i = 0
        while i < colCount {
            topLine = topLine + _RepeatChar(ansi.B_H, colWidths[i])
            if i < colCount - 1 { topLine = topLine + ansi.TB_TJ_TOP }
            else { topLine = topLine + ansi.B_TR }
            i = i + 1
        }
        <: ansi.CURSOR_POS(y + lineIdx, x) + topLine + "\n"
        lineIdx = lineIdx + 1
    }

    # Header row
    if headers.len > 0 {
        headerLine = ""
        if hasBorder { headerLine = ansi.B_V }
        i = 0
        while i < colCount {
            align = "left"
            if i < colAlign.len { align = colAlign[i] }
            cellText = ""
            if i < headers.len { cellText = headers[i] }
            padded = PadCell(cellText, colWidths[i], align)
            headerLine = headerLine + style.Wrap(padded, headerStyle) + ansi.RESET
            if hasBorder {
                if i < colCount - 1 { headerLine = headerLine + ansi.B_V }
                else { headerLine = headerLine + ansi.B_V }
            }
            else {
                if i < colCount - 1 { headerLine = headerLine + "  " }
            }
            i = i + 1
        }
        <: ansi.CURSOR_POS(y + lineIdx, x) + headerLine + "\n"
        lineIdx = lineIdx + 1

        if hasBorder {
            # Header/data separator
            sepLine = ansi.TB_TJ
            i = 0
            while i < colCount {
                sepLine = sepLine + _RepeatChar(ansi.B_H, colWidths[i])
                if i < colCount - 1 { sepLine = sepLine + ansi.TB_X }
                else { sepLine = sepLine + ansi.BJ }
                i = i + 1
            }
            <: ansi.CURSOR_POS(y + lineIdx, x) + sepLine + "\n"
            lineIdx = lineIdx + 1
        }
    }

    # Data rows
    for row : rows {
        rowLine = ""
        if hasBorder { rowLine = ansi.B_V }
        i = 0
        while i < colCount {
            align = "left"
            if i < colAlign.len { align = colAlign[i] }
            cellText = ""
            if i < row.len { cellText = row[i] }
            padded = PadCell(cellText, colWidths[i], align)
            rowLine = rowLine + padded
            if hasBorder {
                if i < colCount - 1 { rowLine = rowLine + ansi.B_V }
                else { rowLine = rowLine + ansi.B_V }
            }
            else {
                if i < colCount - 1 { rowLine = rowLine + "  " }
            }
            i = i + 1
        }
        <: ansi.CURSOR_POS(y + lineIdx, x) + rowLine + "\n"
        lineIdx = lineIdx + 1
    }

    if hasBorder {
        # Bottom border
        botLine = ansi.B_BL
        i = 0
        while i < colCount {
            botLine = botLine + _RepeatChar(ansi.B_H, colWidths[i])
            if i < colCount - 1 { botLine = botLine + ansi.TB_BJ_BOT }
            else { botLine = botLine + ansi.B_BR }
            i = i + 1
        }
        <: ansi.CURSOR_POS(y + lineIdx, x) + botLine + "\n"
    }
}

function _RenderTextarea(w) {
    x = w["_x"]
    y = w["_y"]
    lines = w["props"].get("lines", [])
    cursorRow = w["props"].get("cursorRow", 0)
    cursorCol = w["props"].get("cursorCol", 0)
    scrollY = w["props"].get("scrollY", 0)
    placeholder = w["props"].get("placeholder", "")
    viewportH = w["_height"]
    viewportW = w["_width"]

    # Render visible lines
    lineIdx = 0
    while lineIdx < viewportH {
        lineNum = scrollY + lineIdx
        if lineNum < lines.len {
            content = lines[lineNum]
            if content.len > viewportW { content = content.slice(0, viewportW) }
            <: ansi.CURSOR_POS(y + lineIdx, x) + content + ansi.CLEAR_EOL + "\n"
        } else {
            if lines.len == 0 && lineIdx == 0 && placeholder.len > 0 {
                <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.DIM + placeholder + ansi.RESET + ansi.CLEAR_EOL + "\n"
            } else {
                <: ansi.CURSOR_POS(y + lineIdx, x) + ansi.CLEAR_EOL + "\n"
            }
        }
        lineIdx = lineIdx + 1
    }

    # Position cursor
    cursorScreenRow = cursorRow - scrollY
    if cursorScreenRow >= 0 && cursorScreenRow < viewportH {
        <: ansi.CURSOR_POS(y + cursorScreenRow, x + cursorCol)
    }
    <: ansi.SHOW_CURSOR
}

function _RenderWidget(w) {
    t = w["type"]
    if t == "Text" { _RenderText(w) }
    else if t == "Box" { _RenderBox(w) }
    else if t == "HLine" { _RenderHLine(w) }
    else if t == "Input" { _RenderInput(w) }
    else if t == "Spinner" { _RenderSpinner(w) }
    else if t == "List" { _RenderList(w) }
    else if t == "Progress" { _RenderProgress(w) }
    else if t == "ScrollView" { _RenderScrollView(w) }
    else if t == "TextNode" { _RenderTextNode(w) }
    else if t == "ScrollBar" { _RenderScrollBar(w) }
    else if t == "ScrollBox" { _RenderScrollBox(w) }
    else if t == "Markdown" { _RenderMarkdown(w) }
    else if t == "Code" { _RenderCode(w) }
    else if t == "TextTable" { _RenderTextTable(w) }
    else if t == "Textarea" { _RenderTextarea(w) }
    else if t == "App" {
        for child : w["children"] { _RenderWidget(child) }
    }
}

function RenderTree(widget, screenW, screenH) {
    layout.LayoutRoot(widget, screenW, screenH)
    _RenderWidget(widget)
}
