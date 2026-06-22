# Test: this.xxx assignment vs bare name assignment
class AssignTest {
    val = 0
    flag = false
    method SimpleAssign(v) {
        this.val = v
        return this.val
    }
    method ReadWriteAssign(v) {
        val = val + v
        return val
    }
    method FlagAssign() {
        this.flag = true
        return this.flag
    }
    method GetVal() { return val }
    method GetFlag() { return flag }
}
a = AssignTest()
r1 = a.SimpleAssign(5)
<: "SimpleAssign returned " + str(r1) + " GetVal=" + str(a.GetVal())
r2 = a.ReadWriteAssign(3)
<: "ReadWriteAssign returned " + str(r2) + " GetVal=" + str(a.GetVal())
r3 = a.FlagAssign()
<: "FlagAssign returned " + str(r3) + " GetFlag=" + str(a.GetFlag())
