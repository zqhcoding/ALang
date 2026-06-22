# Test: simple vs read-then-write attribute assignment
class AssignTest {
    val = 0
    flag = false
    method SimpleAssign(v) {
        # Simple assignment: val = v (does this create local var or set attr?)
        val = v
        return val
    }
    method ReadWriteAssign(v) {
        # Read-then-write: val = val + v (should set attr)
        val = val + v
        return val
    }
    method FlagAssign() {
        # Simple boolean assignment: flag = true
        flag = true
        return flag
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
