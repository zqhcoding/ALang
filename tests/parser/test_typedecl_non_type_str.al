#!al
# Guard: a non-type after ":" must fail with a positioned compile-time
# diagnostic (exit 1) instead of the old warning + null-typeName SIGSEGV
# (MakeTypeDeclStmt dereferenced typeName->lineEnd on the null).
a : "str"
