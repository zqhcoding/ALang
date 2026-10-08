# Test: bare member READ of an attribute whose name collides with a builtin
# function
#
# Bug: when a class attribute's name equals a builtin function name (here
# `input`), every bare member READ of that attribute fails at runtime with
# `NameError: undefined module symbol 'input'` - the resolution does not
# reach the declared attribute, nor the builtin value cleanly. The explicit
# this.input form works. Spec 7.5.8 documents this builtin-priority rule
# for bare CALLS of methods; the same collision on plain member READS
# leaves the attribute completely unreachable without the receiver.
#
# Observed: NameError: undefined module symbol 'input'
# Expected: "hidden" (bare member access equivalent to this.input, and the
# control attribute without a colliding name works both ways)

class TextInput {
    ph = ""

    function SetPlaceholder(s) {
        ph = s
        return void
    }

    function Hide() { return "hidden" }
}

class Control {
    prompt = TextInput()

    function Setup() {
        prompt.SetPlaceholder("find:")
        return prompt.Hide()
    }
}

class Collide {
    input = TextInput()

    function Setup() {
        input.SetPlaceholder("find:")
        return input.Hide()
    }

    function SetupThis() {
        this.input.SetPlaceholder("find:")
        return this.input.Hide()
    }
}

c = Control()
r1 = c.Setup()
assert(r1 == "hidden", "control without name collision should work, got " + str(r1))

x = Collide()
r2 = x.SetupThis()
assert(r2 == "hidden", "explicit this. collision access should work, got " + str(r2))

r3 = x.Setup()
assert(r3 == "hidden", "bare collision access should equal this. access, got " + str(r3))

# Escape hatch: builtin.<name>(...) reaches the intrinsic through the shadow.
# Uses the str/len builtins (calling builtin.input would block on stdin).
class Hatch {
    str = "attr-value"

    function Probe() {
        return [str, builtin.str(42), builtin.len("abcd")]
    }
}

h = Hatch()
r4 = h.Probe()
assert(r4[0] == "attr-value", "bare read of attr str should resolve to the attribute")
assert(r4[1] == "42", "builtin.str(42) should reach the builtin, got " + str(r4[1]))
assert(r4[2] == 4, "builtin.len should reach the builtin")

<: "PASS: bare member read with builtin-name collision"
