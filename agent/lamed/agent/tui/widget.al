function _MergeDict(base, override) {
    if override == void { return base }
    result = base.copy()
    keys = override.keys()
    i = 0
    while i < keys.len {
        result[keys[i]] = override[keys[i]]
        i = i + 1
    }
    return result
}

function App(props, children) {
    if props == void { props = {} }
    if children == void { children = [] }
    return {"type": "App", "props": props, "children": children, "style": {}}
}

function Box(props, children) {
    if props == void { props = {} }
    if children == void { children = [] }
    defaults = {"border": false, "borderStyle": "single", "title": "", "padding": 0, "layout": "vertical", "width": "auto", "height": "auto"}
    merged = _MergeDict(defaults, props)
    return {"type": "Box", "props": merged, "children": children, "style": {}}
}

function Text(content, style) {
    if content == void { content = "" }
    if style == void { style = {} }
    return {"type": "Text", "props": {"content": content, "wrap": true}, "children": [], "style": style}
}

function Input(maxWidth, prompt, style) {
    if maxWidth == void { maxWidth = 0 }
    if prompt == void { prompt = "> " }
    if style == void { style = {} }
    return {"type": "Input", "props": {"maxWidth": maxWidth, "prompt": prompt, "value": ""}, "children": [], "style": style}
}

function HLine(style) {
    if style == void { style = {} }
    return {"type": "HLine", "props": {}, "children": [], "style": style}
}

function Spinner(frames, frameRate, running) {
    if frameRate == void { frameRate = 80 }
    if running == void { running = false }
    return {"type": "Spinner", "props": {"frames": frames, "frameRate": frameRate, "running": running}, "children": [], "style": {}}
}

function ScrollView(props, children) {
    if props == void { props = {} }
    if children == void { children = [] }
    defaults = {"width": "auto", "height": "auto", "scrollY": 0}
    merged = _MergeDict(defaults, props)
    return {"type": "ScrollView", "props": merged, "children": children, "style": {}}
}

function List(props) {
    if props == void { props = {} }
    defaults = {"items": [], "selectedIndex": 0, "keymap": {}}
    merged = _MergeDict(defaults, props)
    return {"type": "List", "props": merged, "children": [], "style": {}}
}

function Progress(value, width, style) {
    if value == void { value = 0.0 }
    if width == void { width = 20 }
    if style == void { style = {} }
    return {"type": "Progress", "props": {"value": value, "width": width}, "children": [], "style": style}
}

function TextNode(segments, style) {
    if segments == void { segments = [] }
    if style == void { style = {} }
    return {"type": "TextNode", "props": {"segments": segments}, "children": [], "style": style}
}

function ScrollBar(props, style) {
    if props == void { props = {} }
    if style == void { style = {} }
    defaults = {"direction": "vertical", "viewportSize": 0, "totalSize": 0, "scrollOffset": 0}
    merged = _MergeDict(defaults, props)
    return {"type": "ScrollBar", "props": merged, "children": [], "style": style}
}

function ScrollBox(props, children) {
    if props == void { props = {} }
    if children == void { children = [] }
    defaults = {"border": false, "scrollY": 0, "showScrollBar": true, "scrollBarWidth": 1, "width": "auto", "height": "auto"}
    merged = _MergeDict(defaults, props)
    return {"type": "ScrollBox", "props": merged, "children": children, "style": {}}
}

function Markdown(content, props, style) {
    if content == void { content = "" }
    if props == void { props = {} }
    if style == void { style = {} }
    defaults = {"conceal": true, "width": "auto"}
    merged = _MergeDict(defaults, props)
    merged["content"] = content
    return {"type": "Markdown", "props": merged, "children": [], "style": style}
}

function Code(source, language, props, style) {
    if source == void { source = "" }
    if language == void { language = "" }
    if props == void { props = {} }
    if style == void { style = {} }
    defaults = {"lineNumbers": true, "width": "auto", "language": language}
    merged = _MergeDict(defaults, props)
    merged["source"] = source
    return {"type": "Code", "props": merged, "children": [], "style": style}
}

function TextTable(props, style) {
    if props == void { props = {} }
    if style == void { style = {} }
    defaults = {"headers": [], "rows": [], "colWidths": [], "border": true, "headerStyle": {"bold": true}, "colAlign": [], "width": "auto", "height": "auto"}
    merged = _MergeDict(defaults, props)
    return {"type": "TextTable", "props": merged, "children": [], "style": style}
}

function Textarea(props, style) {
    if props == void { props = {} }
    if style == void { style = {} }
    defaults = {"lines": [], "cursorRow": 0, "cursorCol": 0, "scrollY": 0, "placeholder": "", "editable": true, "width": "auto", "height": "auto"}
    merged = _MergeDict(defaults, props)
    return {"type": "Textarea", "props": merged, "children": [], "style": style}
}
