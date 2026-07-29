// Benchmark: Micro - integer binary operations hot loop
#include <stdio.h>

int main() {
    int n = 1000000;
    long long a = 0, b = 0, c = 0, d = 0, e = 0;
    for (int i = 0; i < n; i++) {
        a += i;
        b -= i;
        c += i * 2;
        d += i % 7;
        e += i / 3;
    }
    printf("%lld\n", a + b + c + d + e);
    return 0;
}
