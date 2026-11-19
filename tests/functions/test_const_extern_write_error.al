#!al
# Negative pin: an extern write into a const outer
# binding (module global or parent local) is a compile error.
const G = 10
function Break() {
    extern G
    G = 11
}
Break()
