#!al
# mod_import_write.al -- helper module for the import-time global-write
# repro: a scalar and a container global, both written by the module's own
# top-level call to extern-declaring functions (the theme-registry shape).

_label = ""
_hits = {}

function PutLabel(x) {
    extern _label
    _label = x
    return void
}

function AddHit(k) {
    extern _hits
    _hits[k] = true
    return void
}

# the module mutates its own globals at import time
PutLabel("self-at-import")
AddHit("boot")

function Label() {
    return _label
}

function HasHit(k) {
    return _hits.get(k, false)
}
