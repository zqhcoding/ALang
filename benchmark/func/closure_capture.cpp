// Benchmark: Function - closure capture and invocation
#include <iostream>
#include <functional>

std::function<int(int)> makeAdder(int n) {
    return [n](int x) { return x + n; };
}

int main() {
    auto add5 = makeAdder(5);
    auto add10 = makeAdder(10);
    auto add20 = makeAdder(20);
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += add5(i) + add10(i) + add20(i);
    }
    std::cout << sum << std::endl;
    return 0;
}
