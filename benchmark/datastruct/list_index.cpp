// Benchmark: Data structure - list index access
#include <iostream>
#include <vector>

int main() {
    std::vector<int> arr;
    for (int i = 0; i < 1000; i++) {
        arr.push_back(i);
    }
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 1000; j++) {
            sum += arr[j];
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
