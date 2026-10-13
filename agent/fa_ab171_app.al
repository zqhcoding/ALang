# fa_ab171_app.al -- #171 A/B fixture app (issue_171_instcallmethodimm).
# A CodeEditor subclass whose CursorCell override returns the
# CursorViewportPos() dict (visible=false once scrolled) - the A/B shape
# that corrupts sibling coroutine state. Lives in the alang repo so the
# downstream atui checkout stays untouched; the ../../atui relative imports
# resolve through the sibling-checkout layout.
import ../../atui/atui/app/config.AppConfig as AppConfig
import ../../atui/atui/app/app.App as App
import ../../atui/atui/core/geometry.Rect as Rect
import ../../atui/atui/widget/containers.Panel as Panel
import ../../atui/atui/widget/code_editor.CodeEditor as CodeEditor

class AbCodeEditor(CodeEditor) {
    # TEMPORARY #171 repro override (issue_171_instcallmethodimm): the
    # frame loop's dynamic dispatch returning the CursorViewportPos() dict.
    # Remove after the VM fix lands.
    function CursorCell() {
        vp = CursorViewportPos()
        if !vp["visible"] {
            return void
        }
        return vp
    }
}

app = App()
cfg = AppConfig()
cfg.mouse = "click"
app.Init(cfg, void)
w = app.caps.width
h = app.caps.height

root = Panel()
root.SetBounds(Rect(0, 0, w, h))

code = ""
i = 0
while i < 40 {
    code = code + "L" + str(i) + "\n"
    i += 1
}

editView = AbCodeEditor()
editView.SetText(code)
editView.SetEditable(true)
editView.SetBounds(Rect(1, 1, 45, h - 3))
root.AddChild(editView)

app.SetRoot(root)
app.focusMgr.Focus(editView)

rc = app.Run()
print("fa_ab171 exit: " + str(rc))
