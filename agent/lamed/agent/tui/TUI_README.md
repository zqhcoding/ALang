# A-Lang TUI Module

General-purpose terminal UI library for A-Lang program language, reusable in any A-Lang project.

## Design Principles

1. **Zero dependency** — No knowledge of Agent, Message, LLM concepts
2. **Component composition** — Build UI trees: `App(Box(Text, Input))`
3. **Layout/render separation** — Layout phase computes positions, render phase outputs
4. **Direct ANSI output** — No cell buffer (suited for interpreted execution)
5. **Extensible** — Add a factory in widget.al + a render branch in render.al

## Module Structure

```
tui/
  ansi.al           ANSI escape code constants (cursor, clear, scroll region, box drawing, frame animation)
  style.al           Style utilities (Apply/Wrap/MergeStyles → fg/bg/bold/dim)
  widget.al           Widget factory functions (16 widget types)
  layout.al           Layout engine (recursive position/size computation)
  render.al           Render pipeline (traverse widget tree → ANSI output)
  input.al            Input wrapper (readLine + maxWidth)
  tui.al              Main module (lifecycle, size, resize, scroll region)
  markdown.al         Markdown parser (ParseMarkdown, ParseInline, HeadingStyle)
  code_tokenizer.al   Code syntax tokenizer (TokenizeCode, TokenizeLine, TokenColor)
```

## Widget List

| Widget | Factory Function | Purpose | Key Props |
|--------|-----------------|---------|-----------|
| App | `App(props, children)` | Root container, full-screen layout | layout |
| Box | `Box(props, children)` | Bordered/padded container | border, padding, title, layout |
| Text | `Text(content, style)` | Static text | content, wrap |
| Input | `Input(maxWidth, prompt, style)` | Single-line input | maxWidth, prompt |
| HLine | `HLine(style)` | Horizontal separator | — |
| Spinner | `Spinner(frames, frameRate, running)` | Animated status indicator | running |
| ScrollView | `ScrollView(props, children)` | Scrollable viewport (no scrollbar) | scrollY |
| List | `List(props)` | Selectable list with highlight | items, selectedIndex |
| Progress | `Progress(value, width, style)` | Progress bar | value(0.0~1.0) |
| TextNode | `TextNode(segments, style)` | Inline rich text with mixed styles | segments |
| ScrollBar | `ScrollBar(props, style)` | Scroll position indicator | direction, viewportSize, totalSize, scrollOffset |
| ScrollBox | `ScrollBox(props, children)` | Scrollable container with built-in scrollbar | scrollY, showScrollBar, border |
| Markdown | `Markdown(content, props, style)` | Render markdown text | content, conceal |
| Code | `Code(source, language, props, style)` | Syntax-highlighted code display | source, language, lineNumbers |
| TextTable | `TextTable(props, style)` | Table with rows, columns, borders | headers, rows, colWidths, colAlign |
| Textarea | `Textarea(props, style)` | Multi-line text display with cursor | lines, cursorRow, cursorCol, scrollY, placeholder |

## New Widget Details

### TextNode

Inline rich text composed of styled segments. Each segment is `{text, style}` where style merges with the parent widget style.

```al
segments = [
    {"text": "Hello ", "style": {}},
    {"text": "bold", "style": {"bold": true}},
    {"text": " world", "style": {"fg": ansi.RGB(86, 156, 214)}}
]
tn = widget.TextNode(segments, {"dim": true})
```

### ScrollBar

Visual scroll position indicator with thumb/track rendering. Supports vertical and horizontal orientations.

```al
sb = widget.ScrollBar({
    "direction": "vertical",
    "viewportSize": 10,
    "totalSize": 50,
    "scrollOffset": 15
}, {"fg": ansi.RGB(100, 100, 100)})
```

### ScrollBox

Scrollable container that extends Box with a built-in ScrollBar. Children are laid out vertically with viewport culling.

```al
sb = widget.ScrollBox({"border": true, "scrollY": 0, "showScrollBar": true, "height": 20}, [
    widget.Text("Line 1", {}),
    widget.Text("Line 2", {}),
    widget.Text("Line 3", {})
])
```

### Markdown

Renders markdown text with styled headings, paragraphs, code blocks, lists, blockquotes, and inline markup. Conceal mode (default true) strips syntax markers.

```al
md = widget.Markdown("# Title\n- item\n> quote\n```py\nprint(42)\n```", {"conceal": true}, {})
```

Supported block types: heading (H1-H6), paragraph, code_block, unordered_list, ordered_list, blockquote, hr.
Supported inline types: **bold**, *italic*, `code`, [links](url).

### Code

Syntax-highlighted code display with optional line numbers. Supports Python, JavaScript, C, and A-Lang.

```al
cd = widget.Code("def hello():\n    return 42", "python", {"lineNumbers": true}, {})
```

Token types with colors: keyword (blue), string (orange), comment (green), number (light green).

### TextTable

Table with aligned columns, grid borders, and header styling. Auto-computes column widths from content.

```al
tt = widget.TextTable({
    "headers": ["Name", "Age", "City"],
    "rows": [["Alice", "30", "NYC"], ["Bob", "25", "LA"]],
    "colAlign": ["left", "right", "center"]
}, {})
```

Supports left/right/center alignment per column, border mode (on/off), and custom header style.

### Textarea

Multi-line text display with cursor positioning and scroll offset. Display-only mode (interactive editing requires future `readKey` VM intrinsic).

```al
ta = widget.Textarea({
    "lines": ["Hello World", "Second line"],
    "cursorRow": 1,
    "cursorCol": 5,
    "scrollY": 0,
    "placeholder": "Type here...",
    "height": 10
}, {})
```

## Style System

Each widget optionally has a `style` field:

```al
style = {
    "fg": ansi.RGB(255, 255, 255),   # Foreground (24-bit TrueColor)
    "bg": ansi.BGRGB(0, 0, 0),       # Background
    "bold": true,                      # Bold
    "dim": false,                      # Dim
}
```

Use `style.Wrap(text, styleDict)` to apply style to text.
Use `style.MergeStyles(base, override)` to merge style dicts (override keys replace base keys).

## Layout System

Box uses `props.layout` to choose child arrangement:

```al
{"layout": "vertical"}    # Top to bottom (default)
{"layout": "horizontal"}  # Left to right
{"layout": "fixed"}       # Children use absolute positions
```

Size rules:
- `"auto"` (default) = fill remaining parent space
- `number` = fixed size
- Last auto component gets all remaining space

## Extension Guide

Adding a new widget type requires three steps:

### 1. Add factory function in widget.al

```al
function Button(label, style) {
    if style == void { style = {} }
    return {"type": "Button", "props": {"label": label}, "children": [], "style": style}
}
```

### 2. Add render branch in render.al

In the `_RenderWidget` function:

```al
else if t == "Button" { _RenderButton(w) }
```

Implement `_RenderButton`:

```al
function _RenderButton(w) {
    x = w["_x"]; y = w["_y"]
    label = w["props"]["label"]
    styled = style.Wrap("[" + label + "]", w["style"])
    <: ansi.CURSOR_POS(y, x) + styled
}
```

### 3. Use

```al
root = widget.App({},
    widget.Button("Click me", {"bold": true})
)
```

## Module Dependencies

```
tui/ansi.al           → (no dependencies)
tui/style.al          → ansi.al
tui/widget.al         → (no dependencies)
tui/layout.al         → (no dependencies)
tui/markdown.al       → ansi.al
tui/code_tokenizer.al → ansi.al
tui/render.al         → ansi.al, style.al, layout.al, markdown.al, code_tokenizer.al
tui/input.al          → (no dependencies, uses readLine() builtin)
tui/tui.al            → ansi.al, input.al
```

## Glossary

- **Widget**: Node in the component tree, dict type with type/props/children/style/_x/_y/_width/_height
- **Layout**: Process of computing widget position and size on screen
- **Render**: Process of outputting widget to terminal
- **Content Mode**: Content output mode (DECSTBM scroll region active, box fixed at bottom)
- **Input Mode**: Input mode (scroll region off, box drawable, readLine available)
- **Conceal**: Markdown rendering mode that strips syntax markers (#, **, *, etc.)
