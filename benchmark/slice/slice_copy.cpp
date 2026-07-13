// Benchmark: Slice - array copy via slicing
#include <iostream>
#include <vector>

int main() {
    std::vector<int> arr = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::vector<int> s(arr.begin(), arr.begin() + 10);
        sum += (long)s.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
