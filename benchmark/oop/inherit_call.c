// Benchmark: OOP - inheritance method call (pure C with struct)
#include <stdio.h>

typedef struct Base {
    int (*foo)();
    int (*bar)();
    int (*baz)();
} Base;

int baseFoo() { return 1; }
int baseBar() { return 2; }
int baseBaz() { return 3; }
int derivedFoo() { return 10; }

typedef struct Derived {
    Base base;
} Derived;

int main() {
    Derived d;
    d.base.foo = derivedFoo;
    d.base.bar = baseBar;
    d.base.baz = baseBaz;
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += d.base.foo() + d.base.bar() + d.base.baz();
    }
    printf("%ld\n", sum);
    return 0;
}
