// Benchmark: Micro - len() call hot loop
#include <iostream>
#include <vector>
#include <string>

int main() {
    std::vector<int> arr = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::string s = "hello world";
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += (long)arr.size() + (long)s.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
