#!al
# Regression guard: `for i in <expr>` is INVALID ALang syntax (the for-loop
# iterator separator is ':', e.g. `for x : arr`). It must fail gracefully with a
# clear error and a non-zero exit code, NEVER an ACCESS_VIOLATION crash.
#
# Root cause (fixed in 80c5e2e3): FindIdentifier() left Token.data.str
# uninitialized (NULL). ParseFor() built the error message via
# ToString(CurrentToken()) on the unexpected Identifier `in`, streaming a NULL
# const char* into std::ostringstream -> strlen(NULL) -> ACCESS_VIOLATION.
#
# Guard: must exit with code 1 and print a message containing
# "invalid for statement, expected ':'" - never a crash.

for i in [1, 2, 3] {
  print("body")
}
