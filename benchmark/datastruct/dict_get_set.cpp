// Benchmark: Data structure - dict get/set
#include <iostream>
#include <unordered_map>

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::unordered_map<int, int> d;
        for (int j = 0; j < 100; j++) {
            d[j] = j * 2;
        }
        for (int j = 0; j < 100; j++) {
            sum += d[j];
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
