#!al
# KNOWN VM BUG RED REPRO (this test fails until the VM defect is fixed).
#
# Bug: a void store to a declared flat attribute leaves a stale snapshot in
# the attrs hash, and every read through a site whose inline cache never
# warmed (void attributes are never cached) resolves through that stale
# hash entry.
#
# Expected behavior: "RESULT clean", exit 0 -- a declared attribute's
#   authoritative value lives in its flat slot; after `attr = void` every
#   read returns void.
# Observed behavior: "RESULT stale raw={line: 0, col: 0}", exit 1 --
#   deterministic on a fresh compile (3/3). Mode note for the fixer: the
#   suite's later rounds load the cached bytecode (AL_CO_MN=0 / AL_CO_MN=2
#   rounds) and may print "RESULT clean"; the authoritative red state is a
#   fresh-compile run:
#     output/bin/al tests/class/test_class_void_store_stale_hash.al
#
# VM chain (lang/c/vm/core/ops/attr.cc + ops/class_ops.cc):
#   1. dir(obj) / len(obj) run LazyPopulateAttrs, copying the flat slots
#      into the name-keyed attrs hash (a one-time snapshot).
#   2. A later assignment of void (attr = void) stores SlotVoid into
#      flatAttrs only; the attrs hash keeps the pre-clear value.
#   3. The read path's inline-cache hit returns the flat slot directly
#      (correct), but an inline-cache MISS scans symInternIds and BREAKS on
#      a SlotVoid flat slot into the attrs hash lookup, which still holds
#      the snapshot. Void attributes never populate the inline cache, so a
#      site whose first execution happens after the void write resolves
#      through the hash on every read.
#
# Real-world trigger (AUI MarkdownEditor in a shell): the editor clears
# _curRaw/_sourceText during the source-mode exit; a later event dispatch
# reads them through cold sites and sees the pre-clear dict, which then
# participates in writes and crashes downstream (KeyError on a missing
# node field). Full analysis: reviews/issues/issue_427_void_store_stale_attr_hash_20261202.md
#
# Resolution: when the VM fix lands this test turns green in every suite
# round; keep it as the permanent regression guard.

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
