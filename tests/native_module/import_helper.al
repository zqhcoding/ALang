#!al
# Source module of the Import guard: one constant and one function that a
# native module reads back through Import and Get.

HELPER_VALUE = 21

function HelperDouble(x) {
  return x * 2
}
