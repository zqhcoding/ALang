// Benchmark: Slice - multi-return value destructuring (pure C with struct)
#include <stdio.h>

typedef struct Pair {
    int first;
    int second;
} Pair;

Pair pairReturn(int a, int b) {
    Pair p;
    p.first = a;
    p.second = b;
    return p;
}

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        Pair p = pairReturn(i, i + 1);
        sum += p.first + p.second;
    }
    printf("%lld\n", sum);
    return 0;
}
