// Benchmark: Builtin - type() call in hot loop
#include <stdio.h>
#include <string.h>

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        const char *t1 = "int";
        const char *t2 = "str";
        const char *t3 = "float";
        if (strcmp(t1, t2) == 0) {
            sum += 1;
        } else {
            sum += 2;
        }
        (void)t3;
    }
    printf("%ld\n", sum);
    return 0;
}
