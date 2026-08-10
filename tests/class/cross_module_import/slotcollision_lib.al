# Bug reproduction support module: slot-collision victim.
#
# Defines module-level globals g00..g19 which land at high offsets in the
# module symbol pool (e.g. g18 at offset 48, past the ~30 builtin symbols).
# Also defines class Test whose method corrupt() declares many locals
# (l00..l49 -> local slots 1..50) and then writes a module global through
# extern <name> (compiled to StoreGlobal, offset == module symbol index).

g00 = 0
g01 = 1
g02 = 2
g03 = 3
g04 = 4
g05 = 5
g06 = 6
g07 = 7
g08 = 8
g09 = 9
g10 = 10
g11 = 11
g12 = 12
g13 = 13
g14 = 14
g15 = 15
g16 = 16
g17 = 17
g18 = 18
g19 = 19

class Test {
    method corrupt() {
l00 = "<OK l00>"
l01 = "<OK l01>"
l02 = "<OK l02>"
l03 = "<OK l03>"
l04 = "<OK l04>"
l05 = "<OK l05>"
l06 = "<OK l06>"
l07 = "<OK l07>"
l08 = "<OK l08>"
l09 = "<OK l09>"
l10 = "<OK l10>"
l11 = "<OK l11>"
l12 = "<OK l12>"
l13 = "<OK l13>"
l14 = "<OK l14>"
l15 = "<OK l15>"
l16 = "<OK l16>"
l17 = "<OK l17>"
l18 = "<OK l18>"
l19 = "<OK l19>"
l20 = "<OK l20>"
l21 = "<OK l21>"
l22 = "<OK l22>"
l23 = "<OK l23>"
l24 = "<OK l24>"
l25 = "<OK l25>"
l26 = "<OK l26>"
l27 = "<OK l27>"
l28 = "<OK l28>"
l29 = "<OK l29>"
l30 = "<OK l30>"
l31 = "<OK l31>"
l32 = "<OK l32>"
l33 = "<OK l33>"
l34 = "<OK l34>"
l35 = "<OK l35>"
l36 = "<OK l36>"
l37 = "<OK l37>"
l38 = "<OK l38>"
l39 = "<OK l39>"
l40 = "<OK l40>"
l41 = "<OK l41>"
l42 = "<OK l42>"
l43 = "<OK l43>"
l44 = "<OK l44>"
l45 = "<OK l45>"
l46 = "<OK l46>"
l47 = "<OK l47>"
l48 = "<OK l48>"
l49 = "<OK l49>"
        extern g18
        g18 = true
        return l47
    }
}
