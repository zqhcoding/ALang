// Benchmark: Function - closure capture and invocation (pure C with function pointers)
#include <stdio.h>

typedef int (*AdderFn)(int, void *);

typedef struct Adder {
    int n;
} Adder;

int adderFn(int x, void *ctx) {
    Adder *a = (Adder *)ctx;
    return x + a->n;
}

Adder makeAdder(int n) {
    Adder a;
    a.n = n;
    return a;
}

int main() {
    Adder add5 = makeAdder(5);
    Adder add10 = makeAdder(10);
    Adder add20 = makeAdder(20);
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += adderFn(i, &add5) + adderFn(i, &add10) + adderFn(i, &add20);
    }
    printf("%lld\n", sum);
    return 0;
}
