# Minimal shared module with class singleton + module-level wrappers.
# This is the pattern used in lamed's OOP refactoring (mode.al, _config.al, etc.)

class Counter {
    count = 0
    method Inc() { this.count = this.count + 1 }
    method Get() { return this.count }
    method Set(v) { this.count = v }
}

_inst = Counter()

function IncCount() {
    extern _inst
    _inst.Inc()
}

function GetCount() {
    extern _inst
    return _inst.Get()
}

function SetCount(v) {
    extern _inst
    _inst.Set(v)
}
