// Benchmark: Data structure - list append and pop
#include <iostream>
#include <vector>

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::vector<int> arr;
        for (int j = 0; j < 100; j++) {
            arr.push_back(j);
        }
        while (!arr.empty()) {
            sum += arr.back();
            arr.pop_back();
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
