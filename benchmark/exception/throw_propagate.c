// Benchmark: Exception - throw propagation through call stack (pure C with error code)
#include <stdio.h>

// Simulate exception with error code: return value, -1 means "threw"
int level3(int n, int *threw) {
    if (n < 0) {
        *threw = 1;
        return 0;
    }
    return n;
}

int level2(int n, int *threw) {
    int r = level3(n, threw);
    if (*threw) return 0;
    return r * 2;
}

int level1(int n, int *threw) {
    int r = level2(n, threw);
    if (*threw) return 0;
    return r + 1;
}

int main() {
    int n = 100000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        int threw = 0;
        int r1 = level1(i, &threw);
        if (!threw) {
            sum += r1;
        }
        threw = 0;
        level1(-1, &threw);
        if (threw) {
            sum += 1;
        }
    }
    printf("%lld\n", sum);
    return 0;
}
