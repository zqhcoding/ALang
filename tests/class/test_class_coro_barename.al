# Test: co bareMethodName(args) inside a class method.
# Without the CompileCo fix, co getVal() compiles via CompileName
# scope chain which loads the function as a raw SlotFunction (no this
# binding). InstCo then creates a coroutine without this, so the
# method cannot access class attributes.

class Box {
    val = 42

    method GetVal() {
        return val
    }

    method RunCoro() {
        cr = co GetVal()
        return cr.result
    }

    method RunCoroWithArg(mult) {
        cr = co GetVal()
        return cr.result * mult
    }
}

b = Box()
result = b.RunCoro()
assert(result == 42, "RunCoro should return 42, got " + str(result))

result2 = b.RunCoroWithArg(2)
assert(result2 == 84, "RunCoroWithArg(2) should return 84, got " + str(result2))

<: "PASS: coroutine bare-name method works"
