# mod_err.al - module imported by test_err.al to demonstrate an error
# surfaced through a module boundary.

function CauseError() {
    x = 0
    y : int
    z = y + 1
    return z
}
