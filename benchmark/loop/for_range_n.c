// Benchmark: Loop - for-range N
#include <stdio.h>

int main() {
    int n = 10000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += i;
    }
    printf("%ld\n", sum);
    return 0;
}
