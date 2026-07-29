// Benchmark: Loop performance (integer iteration)
#include <stdio.h>

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += i;
    }
    printf("%lld\n", sum);
    return 0;
}