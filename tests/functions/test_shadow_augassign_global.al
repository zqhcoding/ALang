#!al
# SPEC 6.7: augmented assignment inherently reads before writing, so an
# augassign whose target resolves to an outer scope without extern is always
# a compile error.
gAug = 0
function Aug() {
    gAug += 1
    return gAug
}
Aug()
