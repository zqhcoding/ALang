#!al
# Regression guard: a void store to a declared attribute must read back as
# void through every read path.
#
# Contract: a declared attribute's authoritative value lives in its flat
# slot. After `attr = void` every read returns void, including reads through
# a site whose inline cache never warmed (void attributes used to be excluded
# from the inline cache, so such a site resolved through the attrs hash,
# whose declared-name entries are a populate-time snapshot taken by
# dir/vars/len).
#
# History: this test was committed red against the stale-snapshot defect
# (a void store left the pre-void value in the attrs hash, and cold read
# sites returned it on every execution; deterministic on a fresh compile,
# while cache-loaded rounds were clean only because their stores took the
# generic path and populated the runtime inline cache). The VM fix makes
# every suite round green.
#
# Read-path chain (lang/c/vm/core/ops/attr.cc + ops/class_ops.cc):
#   1. dir(obj) / len(obj) / vars(obj) refresh the declared-name mirror of
#      the flat slots into the name-keyed attrs hash.
#   2. A later assignment of void (attr = void) stores SlotVoid into
#      flatAttrs only; the attrs hash mirror is refreshed on the next
#      populate, never trusted ahead of the flat slot.
#   3. The read path's inline-cache hit returns the flat slot directly
#      (correct), and an inline-cache MISS now returns the declared slot's
#      void directly instead of falling to the hash.
#
# Real-world trigger (AUI MarkdownEditor in a shell): the editor clears
# _curRaw/_sourceText during the source-mode exit; a later event dispatch
# reads them through cold sites and sees the pre-clear dict, which then
# participates in writes and crashes downstream (KeyError on a missing
# node field). Full analysis: reviews/issues/issue_427_void_store_stale_attr_hash_20261202.md

class Widget {
    _alive = true

    function Invalidate() {
        _alive = true
        return void
    }
}

class View(Widget) {
    _mode = false

    function SetMode(on) {
        _mode = on
        Invalidate()
        return void
    }
}

class Editor(View) {
    _raw = void
    _src = false

    function Seed() {
        _raw = {"line": 0, "col": 0}
        _src = true
        return void
    }

    function Clear() {
        _raw = void
        _src = false
        return void
    }

    # The first execution of this method's _raw read site happens while
    # _raw is void: the site never warms the inline cache, so the read
    # falls through to the attrs hash on every call.
    function Edge() {
        if _raw != void {
            return "stale raw=" + str(_raw)
        }
        return "clean"
    }
}

e = Editor()
e.Seed()
dir(e)
e.Clear()
r = e.Edge()
print("RESULT " + r)
if r != "clean" {
    exit(1)
}
