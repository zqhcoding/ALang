// Benchmark: Builtin - int<->str conversion
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    int n = 1000000;
    long sum = 0;
    char buf[32];
    for (int i = 0; i < n; i++) {
        snprintf(buf, sizeof(buf), "%d", i);
        sum += strlen(buf);
    }
    printf("%ld\n", sum);
    return 0;
}
