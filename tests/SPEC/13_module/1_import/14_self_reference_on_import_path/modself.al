#!al
# The fixture module: a module-level initializer chain in which a function
# references itself by name (here for object identity seeding).

function _Entropy() {
    parts = []
    parts.append(str(id(parts)))
    parts.append(str(id(_Entropy)))
    return parts.join("|")
}

function _InitSeed() {
    return _Entropy() + _Entropy()
}

_InitSeed()

value = "module-ok"
