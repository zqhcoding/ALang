// Benchmark: Builtin - int<->str conversion
#include <iostream>
#include <string>

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::string s = std::to_string(i);
        sum += s.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
