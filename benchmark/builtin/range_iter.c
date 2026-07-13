// Benchmark: Builtin - range iteration
#include <stdio.h>

int main() {
    int n = 10000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 100; j++) {
            sum += j;
        }
    }
    printf("%ld\n", sum);
    return 0;
}
