import ../agent/tui/ansi
import ../agent/tui/style
import ../agent/tui/widget
import ../agent/tui/render
import ../agent/tui/tui

tui.Init()

w = tui.GetWidth()
h = tui.GetHeight()

t1 = widget.Text("Hello, TUI!", {"bold": true, "fg": ansi.RGB(99, 149, 241)})
t2 = widget.HLine({})
t3 = widget.Text("This is a test of the TUI module", {})
children = [t1, t2, t3]

root = widget.Box({"border": true, "title": "Test Box", "padding": 1, "width": w, "height": h}, children)

render.RenderTree(root, w, h)

tui.Cleanup()
<: "Done\n"
