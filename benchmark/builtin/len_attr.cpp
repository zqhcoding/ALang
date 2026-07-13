// Benchmark: Builtin - len attribute on various types
#include <iostream>
#include <vector>
#include <string>

int main() {
    std::vector<int> arr = {1, 2, 3, 4, 5};
    std::string s = "hello world";
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += (long)arr.size();
        sum += (long)s.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
