// Benchmark: OOP - multiple inheritance MRO call
// C++ doesn't support multiple inheritance cleanly for this case, simulate with composition
#include <iostream>

struct A {
    int common() { return 1; }
    int onlyA() { return 10; }
};

struct B {
    int common() { return 2; }
    int onlyB() { return 20; }
};

struct C {
    A a;
    B b;
    int common() { return a.common(); }
    int onlyA() { return a.onlyA(); }
    int onlyB() { return b.onlyB(); }
    int ownMethod() { return 100; }
};

int main() {
    C c;
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += c.common() + c.onlyA() + c.onlyB() + c.ownMethod();
    }
    std::cout << sum << std::endl;
    return 0;
}
