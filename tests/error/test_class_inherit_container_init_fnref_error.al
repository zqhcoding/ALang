#!al
# Guiding error: subclassing a cross-module parent whose attribute initializer
# references module-local code (a function call). The parent's init segment
# cannot be copied into the subclass module's bytecode, so the compiler
# rejects the subclass definition instead of failing later with a misleading
# "symbol not found in class attributes" at the construction site.

import test_class_inherit_container_init_fnref_error_lib.FnRefBase as FnRefBase

class FnRefChild(FnRefBase) {}
