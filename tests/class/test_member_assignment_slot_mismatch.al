#!al
# Member assignment in an initializer binds attribute slots by the ordinal of
# the assignment statement, not by the attribute name.
#
# The n-th member store in an initializer writes the n-th declared attribute,
# whatever name the store uses. An initializer that assigns a subset of the
# declared attributes therefore lands every value after the first skipped
# declaration in the wrong slot, and the value meant for a later attribute
# goes missing. Assigning the leading declarations in order works because
# ordinal and name coincide there. The explicit `this.attr = value` form and
# the bare `attr = value` member store behave the same.
#
# Expected: a member store writes the attribute it names.
# Actual: with declaration order [extra, shots, ax] and an initializer that
# stores shots then ax, shots holds the value meant for ax, extra holds the
# value meant for shots, and ax keeps its declared default. With declaration
# order [shots, extra, ax] the value meant for ax lands in extra.

# Declaration order [shots, ax, extra]; stores shots, ax: ordinals match names.
class PrefixThis {
    shots = []
    ax = void
    extra = []
    function Init(x, y) {
        this.shots = x
        this.ax = y
        return this
    }
}

class PrefixBare {
    shots = []
    ax = void
    extra = []
    function Init(x, y) {
        shots = x
        ax = y
        return this
    }
}

# Declaration order [shots, extra, ax]; stores shots, ax: the second store
# should reach ax but writes the second declaration, extra.
class MiddleThis {
    shots = []
    extra = []
    ax = void
    function Init(x, y) {
        this.shots = x
        this.ax = y
        return this
    }
}

class MiddleBare {
    shots = []
    extra = []
    ax = void
    function Init(x, y) {
        shots = x
        ax = y
        return this
    }
}

# Declaration order [extra, shots, ax]; stores shots, ax: both stores write
# one declaration too early.
class LeadThis {
    extra = []
    shots = []
    ax = void
    function Init(x, y) {
        this.shots = x
        this.ax = y
        return this
    }
}

class LeadBare {
    extra = []
    shots = []
    ax = void
    function Init(x, y) {
        shots = x
        ax = y
        return this
    }
}

listValue = [1, 2]
dictValue = {"k": "v"}

# Control group: ordinal and name coincide.
prefixThis = PrefixThis(listValue, dictValue)
assert(type(prefixThis.shots).name == "list" && len(prefixThis.shots) == 2, "prefix this-store: shots must hold the list")
assert(type(prefixThis.ax).name == "dict", "prefix this-store: ax must hold the dict")
<: "prefix this-store: PASS\n"

prefixBare = PrefixBare(listValue, dictValue)
assert(type(prefixBare.shots).name == "list" && len(prefixBare.shots) == 2, "prefix bare store: shots must hold the list")
assert(type(prefixBare.ax).name == "dict", "prefix bare store: ax must hold the dict")
<: "prefix bare store: PASS\n"

# Skipped middle declaration.
middleThis = MiddleThis(listValue, dictValue)
<: "skipped middle, this-store: shots=" + type(middleThis.shots).name + " ax=" + type(middleThis.ax).name + " extra=" + type(middleThis.extra).name + "\n"
assert(type(middleThis.shots).name == "list" && len(middleThis.shots) == 2, "skipped middle this-store: shots must hold the list")
assert(type(middleThis.ax).name == "dict", "skipped middle this-store: ax must hold the dict")
assert(type(middleThis.extra).name == "list", "skipped middle this-store: extra must keep its declared default")
<: "skipped middle declaration, this-store: PASS\n"

middleBare = MiddleBare(listValue, dictValue)
<: "skipped middle, bare store: shots=" + type(middleBare.shots).name + " ax=" + type(middleBare.ax).name + " extra=" + type(middleBare.extra).name + "\n"
assert(type(middleBare.shots).name == "list" && len(middleBare.shots) == 2, "skipped middle bare store: shots must hold the list")
assert(type(middleBare.ax).name == "dict", "skipped middle bare store: ax must hold the dict")
assert(type(middleBare.extra).name == "list", "skipped middle bare store: extra must keep its declared default")
<: "skipped middle declaration, bare store: PASS\n"

# Skipped leading declaration.
leadThis = LeadThis(listValue, dictValue)
<: "skipped leading, this-store: shots=" + type(leadThis.shots).name + " ax=" + type(leadThis.ax).name + " extra=" + type(leadThis.extra).name + "\n"
assert(type(leadThis.shots).name == "list" && len(leadThis.shots) == 2, "skipped leading this-store: shots must hold the list")
assert(type(leadThis.ax).name == "dict", "skipped leading this-store: ax must hold the dict")
assert(type(leadThis.extra).name == "list", "skipped leading this-store: extra must keep its declared default")
<: "skipped leading declaration, this-store: PASS\n"

leadBare = LeadBare(listValue, dictValue)
<: "skipped leading, bare store: shots=" + type(leadBare.shots).name + " ax=" + type(leadBare.ax).name + " extra=" + type(leadBare.extra).name + "\n"
assert(type(leadBare.shots).name == "list" && len(leadBare.shots) == 2, "skipped leading bare store: shots must hold the list")
assert(type(leadBare.ax).name == "dict", "skipped leading bare store: ax must hold the dict")
assert(type(leadBare.extra).name == "list", "skipped leading bare store: extra must keep its declared default")
<: "skipped leading declaration, bare store: PASS\n"

<: "all member assignment cases: PASS\n"
