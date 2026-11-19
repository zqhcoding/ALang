#!al
# Guiding error: constructing an imported class without providing its bare
# attribute (no initializer anywhere). The alias sequential path must reject
# this at compile time with the same message shape as same-module classes
# , instead of silently storing void.
import class_import_bare_lib.MBare as MBare

b = MBare()
