// Benchmark: Builtin - type() on a user-class instance plus name compare (C++ twin)
// C analog: each instance carries its class-name tag; the loop reads the
// tag and compares it against a constant name. 1M iterations.
#include <stdio.h>
#include <string.h>

typedef struct {
  const char *name;
} Cell;

int main() {
  int n = 1000000;
  Cell obj;
  obj.name = "Cell";
  long hits = 0;
  for (int i = 0; i < n; ++i) {
    const char *t = obj.name;
    if (strcmp(t, "Cell") == 0) {
      hits += 1;
    }
  }
  printf("%ld\n", hits);
  return 0;
}
