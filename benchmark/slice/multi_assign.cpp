// Benchmark: Slice - multi-return value destructuring
#include <iostream>
#include <utility>

std::pair<int, int> pairReturn(int a, int b) {
    return std::make_pair(a, b);
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        auto p = pairReturn(i, i + 1);
        sum += p.first + p.second;
    }
    std::cout << sum << std::endl;
    return 0;
}
