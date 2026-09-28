# Regression case: VM stack-slot corruption triggered by logging.debug on
# an f-string (logging internally calls sys.frame(1) to introspect the
# caller frame). Stdlib-only -- replicates the triggering workload with
# faithful copies of the involved widget/host classes, no external imports.
#
# Scenario: a Dropdown-like widget pushes an overlay panel while handling
# a key event (OnEvent -> Toggle -> Expand -> PushOverlay), where
# PushOverlay logs via log.debug(%"...") with object-field interpolation.
# After a collapse + re-expand cycle, the SECOND PushOverlay inserts the
# new panel's z-layer BELOW the root layer.
#
# Observed (bug): host.zorder.Order() returns [panel, root] -- the overlay
#   would paint under the root widget; the script prints "REPRODUCED" and
#   exits 1.
# Expected: the last pushed overlay is always the topmost entry of
#   Order() (ascending z), i.e. [root, panel].
#
# Isolation notes:
#   - The identical first Expand() invoked directly (Toggle() without the
#     OnEvent frame) keeps layer ordering correct.
#   - Removing the log.debug call makes the bug disappear, isolating the
#     trigger to sys.frame(1) inside the logging call interacting with the
#     OnEvent call frames.
#
# The sibling .expected file pins the currently observed (buggy) output so
# the suite stays green while the bug is open. When the VM fix lands, this
# test fails; flip the .expected to //EXIT_CODE=0 with the PASS marker and
# keep the ordering assertions as the permanent regression check. Do not
# flip it without the VM fix -- that would mask the bug.

import time
import logging

log = logging.getLogger("atui.widget")

# ---- geometry stub ----

class Rect {
    x = 0
    y = 0
    width = 0
    height = 0
}

function MakeRect(x, y, width, height) {
    r = Rect()
    r.x = x
    r.y = y
    r.width = width
    r.height = height
    return r
}

# ---- events stub ----

class KeyEvent {
    key = ""
    mods = 0
    kind = "down"
}

function NewKey(key) {
    ev = KeyEvent()
    ev.key = key
    ev.mods = 0
    ev.kind = "down"
    ev.timestamp = time.monotonicMs()
    return ev
}

# ---- render/zlayer.al verbatim ----

class ZLayer {
    z = 0
    widgets = []
}

class ZOrder {
    _layers = []
    _topZ = 0

    function AddWidget(w, z) {
        if z == void { z = this._topZ }
        layer = void
        for l : this._layers {
            if l.z == z {
                layer = l
                break
            }
        }
        if layer == void {
            layer = ZLayer()
            layer.z = z
            pos = 0
            while pos < len(this._layers) && this._layers[pos].z < z {
                pos += 1
            }
            this._layers.insert(pos, layer)
        }
        layer.widgets.append(w)
        return void
    }

    function Raise(w) {
        this.Remove(w)
        this._topZ += 1
        this.AddWidget(w, this._topZ)
        return void
    }

    function Remove(w) {
        keep = []
        for l : this._layers {
            if l.widgets.contains(w) {
                l.widgets.remove(w)
            }
            if len(l.widgets) > 0 {
                keep.append(l)
            }
        }
        this._layers = keep
        return void
    }

    function Order() {
        out = []
        for l : this._layers {
            for w : l.widgets {
                out.append(w)
            }
        }
        return out
    }
}

# ---- widget base subset ----

class Widget {
    parent = void
    children = []
    _bounds = void
    visible = true
    enabled = true
    focusable = false
    _focusMgr = void
    _absCache = void
    _absValid = false

    function OnFocusIn() { return void }
    function OnFocusOut() { return void }
    function OnEvent(ev) { return false }
    function IsDestroyed() { return false }

    function SetFocusManager(fm) {
        this._focusMgr = fm
        if fm != void && this.focusable {
            fm.Register(this)
        }
        for c : this.children {
            c.SetFocusManager(fm)
        }
        return void
    }

    function SetBounds(r) {
        b = this._bounds
        if b == void || r.x != b.x || r.y != b.y
            || r.width != b.width || r.height != b.height {
            this._bounds = r
            this._absValid = false
        }
        return void
    }

    function Bounds() {
        if this._bounds == void {
            return MakeRect(0, 0, 0, 0)
        }
        return this._bounds
    }

    function AbsoluteBounds() {
        if this._absValid {
            return this._absCache
        }
        bx = 0
        by = 0
        if this._bounds != void {
            bx = this._bounds.x
            by = this._bounds.y
        }
        if this.parent != void {
            pabs = this.parent.AbsoluteBounds()
            bx = pabs.x + bx
            by = pabs.y + by
        }
        abs = MakeRect(bx, by, 1, 1)
        this._absCache = abs
        this._absValid = true
        return abs
    }
}

# ---- focus subset ----

class FocusManager {
    _ring = []
    _current = void

    function Register(w) {
        if !w.focusable {
            return void
        }
        if !this._ring.contains(w) {
            this._ring.append(w)
        }
        return void
    }

    function Focus(w) {
        if this._current == w {
            return void
        }
        old = this._current
        this._current = w
        if old != void {
            old.OnFocusOut()
        }
        w.OnFocusIn()
        return void
    }

    function Focused() { return this._current }
}

# ---- window subset ----

class Window(Widget) {
    focusable = true
    modal = false
    _host = void

    function SetHost(h) {
        this._host = h
        return void
    }

    function Close() {
        this.OnClose()
        if this._host != void {
            this._host.PopOverlay(this)
        }
        return void
    }

    function OnClose() { return void }
}

# ---- dropdown subset ----

class DropdownPanel(Window) {
    _items = []
    _cursor = 0

    function SetItems(items) {
        this._items = items
        return void
    }

    function SetCursor(i) {
        this._cursor = i
        return void
    }
}

class Dropdown(Widget) {
    focusable = true
    _items = []
    _selected = -1
    _expanded = false
    _panel = void
    _app = void

    function Attach(app) {
        this._app = app
        return void
    }

    function SetOptions(items) {
        this._items = items
        return void
    }

    function IsExpanded() { return this._expanded }

    function Expand() {
        if this._expanded {
            return void
        }
        this._expanded = true
        if this._app != void {
            this._ShowPanel()
        }
        return void
    }

    function Collapse() {
        if !this._expanded {
            return void
        }
        this._expanded = false
        p = this._panel
        this._panel = void
        if p != void {
            p.Close()
        }
        return void
    }

    function Toggle() {
        if this._expanded {
            this.Collapse()
        } else {
            this.Expand()
        }
        return void
    }

    function _ShowPanel() {
        p = DropdownPanel()
        p.SetItems(this._items)
        cursor = 0
        if this._selected >= 0 {
            cursor = this._selected
        }
        p.SetCursor(cursor)
        b = this.AbsoluteBounds()
        scrH = 12
        ph = len(this._items)
        y = b.y + 1
        if y + ph > scrH {
            y = b.y - ph
            if y < 0 {
                y = 0
            }
        }
        p.SetBounds(MakeRect(b.x, y, 14, ph))
        this._panel = p
        this._app.PushOverlay(p)
        return void
    }

    function OnEvent(ev) {
        if ev.kind == "down" && ev.mods == 0 {
            if ev.key == "Enter" || ev.key == "Space" || ev.key == " " {
                this.Toggle()
                return true
            }
            return Widget.OnEvent(ev)
        }
        return Widget.OnEvent(ev)
    }
}

# ---- host subset (with the exact log f-string placement) ----

class Host {
    root = void
    zorder = void
    focusMgr = void
    _modalTop = void
    _focusStack = []

    function Init() {
        this.focusMgr = FocusManager()
        this.zorder = ZOrder()
        return this
    }

    function SetRoot(w) {
        this.root = w
        w.SetFocusManager(this.focusMgr)
        this.zorder.AddWidget(w, 0)
        return void
    }

    function PushOverlay(w) {
        this.zorder.Raise(w)
        w.SetHost(this)
        w.SetFocusManager(this.focusMgr)
        this._focusStack.append(this.focusMgr.Focused())
        if w.focusable {
            this.focusMgr.Focus(w)
        }
        if w.modal {
            this._modalTop = w
        }
        log.debug(%"overlay push modal={w.modal} focusable={w.focusable}")
        return void
    }

    function PopOverlay(w) {
        this.zorder.Remove(w)
        if this._modalTop == w {
            this._modalTop = void
        }
        if len(this._focusStack) > 0 {
            prev = this._focusStack.pop()
            if prev != void && !prev.IsDestroyed() {
                this.focusMgr.Focus(prev)
            }
        }
        return void
    }
}

# ---- app stub ----

class FakeApp {
    host = void

    function Init(h) {
        this.host = h
        return this
    }

    function PushOverlay(w) {
        this.host.PushOverlay(w)
        return void
    }

    function PopOverlay(w) {
        this.host.PopOverlay(w)
        return void
    }
}

# ---- scenario: OnEvent-mediated first expand, then direct re-expand ----

host = Host().Init()
root = Widget()
root.SetBounds(MakeRect(0, 0, 40, 12))
host.SetRoot(root)
app = FakeApp().Init(host)
dd = Dropdown()
dd.SetOptions(["apple", "banana", "cherry"])
dd.SetBounds(MakeRect(2, 2, 14, 1))
root.children.append(dd)
dd.parent = root
dd.Attach(app)

dd.OnEvent(NewKey("Enter"))
dd.Collapse()
dd.SetBounds(MakeRect(2, 10, 14, 1))
dd.Expand()
order = host.zorder.Order()
top = order[len(order) - 1]
ok = isinstance(top, DropdownPanel) && top.Bounds().y == 7
print(%"top widget bounds: {top.Bounds().x},{top.Bounds().y} panelOnTop: {ok}")
if !ok {
    print("REPRODUCED: overlay z-order inverted after OnEvent-mediated first expand")
    exit(1)
}
print("PASS: overlay z-order correct after OnEvent-mediated expand")
