#!al
# Matrix: attribute-initializer inheritance across chain shapes.
#
# Shapes: direct-cross, cross->same (grandchild in the base-importing
# module), same->cross (grandchild in a third module), cross->cross,
# cross->same->same (two same-module links), mixed multi-inheritance (one
# cross + one same base), and child-body / named-arg overrides. Every
# shape x every written form (bool scalar, void, list, dict, set, multi
# scalar) must land the base default; overrides win per the 7.9.1
# priority chain.
#
# SPEC 7.9.1: initializer inheritance is independent of written form and
# of which link in the chain crosses a module boundary.

import class_inherit_matrix_mid.MidBool as MidBool
import class_inherit_matrix_mid.MidVoid as MidVoid
import class_inherit_matrix_mid.MidList as MidList
import class_inherit_matrix_mid.MidDict as MidDict
import class_inherit_matrix_mid.MidSet as MidSet
import class_inherit_matrix_mid.MidScalar as MidScalar
import class_inherit_matrix_mid.MidMethod as MidMethod
import class_inherit_matrix_mid.SameBool as SameBool
import class_inherit_matrix_lib3 as mid3
import class_inherit_matrix_lib3.CrossXVoid as CrossXVoid
import class_inherit_matrix_lib.MBool as MBool
import class_inherit_matrix_lib.MVoid as MVoid
import class_inherit_matrix_lib.MList as MList
import class_inherit_matrix_lib.MDict as MDict
import class_inherit_matrix_lib.MSet as MSet
import class_inherit_matrix_lib.MScalar as MScalar
import class_inherit_matrix_lib.MMethod as MMethod

# --- Shape 1: direct cross child (all forms) ---
class DBool(MBool) {
}
class DVoid(MVoid) {
}
class DList(MList) {
}
class DDict(MDict) {
}
class DSet(MSet) {
}
class DScalar(MScalar) {
}
assert(DBool().vb == false, "direct: bool")
assert(DVoid().vv == void, "direct: void")
assert(DList().vl.len == 2, "direct: list")
assert(DDict().vd["k"] == 1, "direct: dict")
assert(DSet().vs.len == 1, "direct: set")
assert(DScalar().si == 7 && DScalar().ss == "base", "direct: scalars")

# --- Shape 2: cross -> same (grandchild in this module) ---
class G2Bool(MidBool) {
}
class G2Void(MidVoid) {
}
class G2List(MidList) {
}
class G2Dict(MidDict) {
}
class G2Set(MidSet) {
}
class G2Scalar(MidScalar) {
}
class G2Method(MidMethod) {
}
assert(G2Bool().vb == false, "cross->same: bool")
assert(G2Void().vv == void, "cross->same: void")
assert(G2List().vl.len == 2, "cross->same: list")
assert(G2Dict().vd["k"] == 1, "cross->same: dict")
assert(G2Set().vs.len == 1, "cross->same: set")
assert(G2Scalar().si == 7 && G2Scalar().ss == "base", "cross->same: scalars")
assert(G2Method().ViaNamespace() == "ns:m", "cross->same: method namespace call")

# --- Shape 3: same -> cross (grandchild in a third module) ---
m3b = mid3.SameXBool()
assert(m3b.vb == false, "same->cross: bool")
m3v = mid3.SameXVoid()
assert(m3v.vv == void, "same->cross: void")
m3l = mid3.SameXList()
assert(m3l.vl.len == 2, "same->cross: list")

# --- Shape 4: cross -> cross -> cross (three modules) ---
m4 = mid3.CrossXVoid()
assert(m4.vv == void, "cross->cross: void")
assert(m4.ViaNamespace() == "ns:m", "cross->cross: method")

# --- Shape 5: cross -> same -> same (two same-module links) ---
class G5Void(MidVoid) {
}
class G5List(MidList) {
}
class Grand5Void(G5Void) {
}
class Grand5List(G5List) {
}
assert(Grand5Void().vv == void, "cross->same->same: void")
assert(Grand5List().vl.len == 2, "cross->same->same: list")

# --- Shape 6: mixed multi-inheritance (cross + same bases) ---
class M6(MidVoid, SameBool) {
}
m6 = M6()
assert(m6.vv == void, "mixed MI: void from cross base")
assert(m6.vb == false, "mixed MI: bool from same base")

# --- Shape 7: cross -> cross grandchild defined here ---
class G7Void(CrossXVoid) {
}
assert(G7Void().vv == void, "cross->cross->here: void")
assert(G7Void().ViaNamespace() == "ns:m", "cross->cross->here: method")

# --- Overrides ---
class OvVoid(MVoid) {
    vv = "overridden"
}
assert(OvVoid().vv == "overridden", "override: child body beats base")

class OvNamed(MidVoid) {
}
on = OvNamed(vv="named")
assert(on.vv == "named", "override: named arg beats chain")

<: "All matrix initializer-inheritance cases passed\n"
