// Benchmark: Micro - string subscript (char access) hot loop
#include <stdio.h>
#include <string.h>

int main() {
    const char *s = "abcdefghij";
    int n = 1000000;
    long sum = 0;
    int slen = strlen(s);
    for (int i = 0; i < n; i++) {
        char c = s[i % slen];
        if (c == 'a') {
            sum += 1;
        } else {
            sum += 2;
        }
    }
    printf("%ld\n", sum);
    return 0;
}
