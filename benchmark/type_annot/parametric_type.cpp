// Benchmark: Type annotation - parametric type annotation
#include <iostream>
#include <vector>

int processList(const std::vector<int> &items) {
    long sum = 0;
    for (int x : items) {
        sum += x;
    }
    return sum;
}

int main() {
    std::vector<int> arr = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += processList(arr);
    }
    std::cout << sum << std::endl;
    return 0;
}
