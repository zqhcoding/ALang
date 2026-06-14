function _GetPadding(w) {
    return w["props"].get("padding", 0)
}

function _GetBorder(w) {
    return w["props"].get("border", false)
}

function _BoxInnerWidth(w) {
    p = _GetPadding(w)
    border = _GetBorder(w)
    inner = w["_width"]
    if border == true {
        inner = inner - 2
    }
    inner = inner - 2 * p
    if inner < 0 { inner = 0 }
    return inner
}

function _BoxInnerHeight(w) {
    p = _GetPadding(w)
    border = _GetBorder(w)
    inner = w["_height"]
    if border == true {
        inner = inner - 2
    }
    inner = inner - 2 * p
    if inner < 0 { inner = 0 }
    return inner
}

function _GetHeight(w) {
    return w["props"].get("height", "auto")
}

function _GetWidth(w) {
    return w["props"].get("width", "auto")
}

function _CountAutoHeight(children) {
    count = 0
    for c : children {
        if _GetHeight(c) == "auto" {
            count = count + 1
        }
    }
    return count
}

function LayoutVertical(widget, x, y, availW, availH) {
    widget["_x"] = x
    widget["_y"] = y
    widget["_width"] = availW
    widget["_height"] = availH

    children = widget["children"]
    if children.len == 0 { return }

    padding = _GetPadding(widget)
    hasBorder = _GetBorder(widget)
    offsetY = 0
    if hasBorder { offsetY = 1 }
    offsetY = offsetY + padding

    innerW = _BoxInnerWidth(widget)
    innerH = _BoxInnerHeight(widget)

    autoCount = _CountAutoHeight(children)
    fixedTotal = 0
    for c : children {
        h = _GetHeight(c)
        if h != "auto" {
            fixedTotal = fixedTotal + h
        }
    }
    autoH = innerH
    if autoCount > 0 {
        autoH = (innerH - fixedTotal) / autoCount
        if autoH < 0 { autoH = 0 }
    }

    cy = offsetY
    for c : children {
        pw = _GetWidth(c)
        ph = _GetHeight(c)
        childW = innerW
        childH = autoH
        if pw != "auto" { childW = pw }
        if ph != "auto" { childH = ph }
        LayoutVertical(c, x + offsetY, y + cy, childW, childH)
        cy = cy + childH
    }
}

function LayoutHorizontal(widget, x, y, availW, availH) {
    widget["_x"] = x
    widget["_y"] = y
    widget["_width"] = availW
    widget["_height"] = availH

    children = widget["children"]
    if children.len == 0 { return }

    padding = _GetPadding(widget)
    hasBorder = _GetBorder(widget)
    offsetX = 0
    if hasBorder { offsetX = 1 }
    offsetX = offsetX + padding

    innerW = _BoxInnerWidth(widget)
    innerH = _BoxInnerHeight(widget)

    autoCount = 0
    fixedTotal = 0
    for c : children {
        pw = _GetWidth(c)
        if pw != "auto" {
            fixedTotal = fixedTotal + pw
        } else {
            autoCount = autoCount + 1
        }
    }
    autoW = innerW
    if autoCount > 0 {
        autoW = (innerW - fixedTotal) / autoCount
        if autoW < 0 { autoW = 0 }
    }

    cx = offsetX
    for c : children {
        pw = _GetWidth(c)
        ph = _GetHeight(c)
        childW = autoW
        childH = innerH
        if pw != "auto" { childW = pw }
        if ph != "auto" { childH = ph }
        LayoutVertical(c, x + cx, y + offsetX, childW, childH)
        cx = cx + childW
    }
}

function LayoutRoot(widget, screenW, screenH) {
    layout = widget["props"].get("layout", "vertical")
    if layout == "horizontal" {
        LayoutHorizontal(widget, 1, 1, screenW, screenH)
    } else {
        LayoutVertical(widget, 1, 1, screenW, screenH)
    }
}

function LayoutScrollBox(widget, x, y, availW, availH) {
    widget["_x"] = x
    widget["_y"] = y
    widget["_width"] = availW
    widget["_height"] = availH

    children = widget["children"]
    if children.len == 0 { return }

    hasBorder = widget["props"].get("border", false)
    showBar = widget["props"].get("showScrollBar", true)
    barWidth = widget["props"].get("scrollBarWidth", 1)

    # Compute inner dimensions
    innerW = availW
    innerH = availH
    offsetX = 0
    offsetY = 0
    if hasBorder {
        innerW = innerW - 2
        innerH = innerH - 2
        offsetX = 1
        offsetY = 1
    }
    if showBar {
        innerW = innerW - barWidth
    }

    # Lay out children vertically inside the content area
    cy = 0
    for c : children {
        ph = _GetHeight(c)
        pw = _GetWidth(c)
        childH = ph
        if childH == "auto" { childH = 1 }
        childW = pw
        if childW == "auto" { childW = innerW }
        LayoutVertical(c, x + offsetX, y + offsetY + cy, childW, childH)
        cy = cy + childH
    }
}
