# Constants module for the out-of-bounds-mode guard of the cross-module
# class-attribute initializer fix: padding globals ahead of the import push
# the parent unit's initializer symbol offset above the subclass unit's
# symbol count, the shape that used to crash the copied-segment path with
# "global symbol offset out of bounds".
PAD0 = 0
PAD1 = 1
K = 42
