# Matrix third module: grandchildren that cross modules FROM the mid module's
# perspective (same->cross link), used by the matrix driver via import.

import class_inherit_matrix_mid.SameBool as SameBool
import class_inherit_matrix_mid.SameVoid as SameVoid
import class_inherit_matrix_mid.SameList as SameList
import class_inherit_matrix_lib.MVoid as MVoid
import class_inherit_matrix_lib.MMethod as MMethod

class SameXBool(SameBool) {
}
class SameXVoid(SameVoid) {
}
class SameXList(SameList) {
}

class CrossXVoid(MVoid, MMethod) {
}
