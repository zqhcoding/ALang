// Benchmark: Function - keyword arguments
#include <stdio.h>

int compute(int a, int b, int c) {
    return a + b * 2 + c * 3;
}

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += compute(i, i, i);
    }
    printf("%lld\n", sum);
    return 0;
}
