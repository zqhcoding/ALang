// Benchmark: Exception - try/catch in hot loop (pure C with error code)
#include <stdio.h>

// Return 0 on success, 1 on "throw"; result in *out
int riskyCompute(int n, int *out) {
    if (n % 100 == 0) {
        return 1;
    }
    *out = n * 2;
    return 0;
}

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 1; i < n; i++) {
        int out;
        if (riskyCompute(i, &out) == 0) {
            sum += out;
        } else {
            sum += 1;
        }
    }
    printf("%lld\n", sum);
    return 0;
}
