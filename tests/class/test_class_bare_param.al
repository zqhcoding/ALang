class ParamTest {
    val = 0
    method Set(v) {
        val = v
        return val
    }
    method Get() { return val }
}
p = ParamTest()
r = p.Set(5)
<: "Set returned " + str(r) + " Get=" + str(p.Get())
