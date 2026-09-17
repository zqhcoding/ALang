#!al
# SPEC 6.7: multiple assignment targets follow the same rule -- creating a
# new local for an outer name that was already read is a compile error.
gM = 0
gN = 0
function Split() {
    a = gM
    gM, gN = [1, 2]
    return a
}
Split()
