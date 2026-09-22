#!al
# Guiding error: too many positional arguments for an imported class must be
# rejected at compile time against the class's attribute count (same rule as
# same-module classes).
import class_import_bare_lib.MBare as MBare

b = MBare("a", "b")
