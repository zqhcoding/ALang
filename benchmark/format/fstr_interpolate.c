// Benchmark: Format - string interpolation
#include <stdio.h>
#include <string.h>

int main() {
    int n = 100000;
    long sum = 0;
    char buf[128];
    for (int i = 0; i < n; i++) {
        int len = snprintf(buf, sizeof(buf), "val=%d, dbl=%d, half=%d", i, i * 2, i / 2);
        sum += len;
    }
    printf("%ld\n", sum);
    return 0;
}
