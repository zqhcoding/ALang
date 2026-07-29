// Benchmark: Function - default arguments (pure C with wrapper)
#include <stdio.h>

int computeFull(int a, int b, int c) {
    return a + b + c;
}

int compute(int a) {
    return computeFull(a, 10, 20);
}

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += compute(i);
    }
    printf("%lld\n", sum);
    return 0;
}
