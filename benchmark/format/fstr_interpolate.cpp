// Benchmark: Format - string interpolation
#include <iostream>
#include <string>

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::string s = "val=" + std::to_string(i) + ", dbl=" + std::to_string(i * 2) + ", half=" + std::to_string(i / 2);
        sum += (long)s.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
