class FlagTest {
    flag = false
    method SetFlag() {
        # flag was read earlier? No. This is a simple assignment.
        flag = true
        return this.flag
    }
    method GetFlag() { return flag }
}
f = FlagTest()
r = f.SetFlag()
<: "SetFlag returned " + str(r) + " GetFlag=" + str(f.GetFlag())
