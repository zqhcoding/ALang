// Benchmark: OOP - multiple inheritance MRO call (pure C with composition)
#include <stdio.h>

typedef struct A {
    int dummy;
} A;

typedef struct B {
    int dummy;
} B;

typedef struct C {
    A a;
    B b;
} C;

int aCommon() { return 1; }
int aOnlyA() { return 10; }
int bOnlyB() { return 20; }
int cOwnMethod() { return 100; }

int main() {
    C c;
    c.a.dummy = 0;
    c.b.dummy = 0;
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += aCommon() + aOnlyA() + bOnlyB() + cOwnMethod();
    }
    printf("%ld\n", sum);
    return 0;
}
