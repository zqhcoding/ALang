// Benchmark: OOP - inheritance method call
#include <iostream>

struct Base {
    virtual int foo() { return 1; }
    virtual int bar() { return 2; }
    virtual int baz() { return 3; }
    virtual ~Base() {}
};

struct Derived : Base {
    int foo() override { return 10; }
};

int main() {
    Derived d;
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += d.foo() + d.bar() + d.baz();
    }
    std::cout << sum << std::endl;
    return 0;
}
