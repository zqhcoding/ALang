// Benchmark: Loop - simple while loop with arithmetic
#include <stdio.h>

int main() {
    int n = 2000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += i * 2 - 1;
    }
    printf("%lld\n", sum);
    return 0;
}
