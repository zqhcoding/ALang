// Benchmark: Micro - string equality compare hot loop (local vs constant)
// Mirrors str_equal.al: 1M equality checks of a 64-char string against a
// constant tag. The tag is copied into a runtime buffer so the compiler
// cannot fold the comparison away; the loop always pays a real memcmp.
#include <stdio.h>
#include <string.h>

int main() {
  int n = 1000000;
  const char *tag = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
  char buf[65];
  memcpy(buf, tag, 65);
  long hits = 0;
  for (int i = 0; i < n; ++i) {
    if (strcmp(buf, tag) == 0) {
      hits += 1;
    }
  }
  printf("%ld\n", hits);
  return 0;
}
