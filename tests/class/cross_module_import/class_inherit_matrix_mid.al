# Matrix middle layer: same-module subclasses of the lib bases (the
# cross->same link), plus same-module bases for the same->cross link.

import class_inherit_matrix_lib.MBool as MBool
import class_inherit_matrix_lib.MVoid as MVoid
import class_inherit_matrix_lib.MList as MList
import class_inherit_matrix_lib.MDict as MDict
import class_inherit_matrix_lib.MSet as MSet
import class_inherit_matrix_lib.MScalar as MScalar
import class_inherit_matrix_lib.MMethod as MMethod
import class_inherit_matrix_lib.MBare as MBare

class MidBool(MBool) {
}
class MidVoid(MVoid) {
}
class MidList(MList) {
}
class MidDict(MDict) {
}
class MidSet(MSet) {
}
class MidScalar(MScalar) {
}
class MidMethod(MMethod) {
}

# Same-module bases for the same->cross link in the driver.
class SameBool {
    vb = false
}
class SameVoid {
    vv = void
}
class SameList {
    vl = [1, 2]
}
