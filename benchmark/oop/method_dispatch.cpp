// Benchmark: OOP - method dispatch hot loop
#include <iostream>

struct Counter {
    int count;
    int inc() { return ++count; }
    int dec() { return --count; }
    int get() { return count; }
    int reset() { count = 0; return count; }
};

int main() {
    Counter c = {0};
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += c.inc();
        sum += c.dec();
        sum += c.get();
    }
    std::cout << sum << std::endl;
    return 0;
}
