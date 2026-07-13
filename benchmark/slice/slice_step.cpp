// Benchmark: Slice - string step slicing
#include <iostream>
#include <string>

int main() {
    std::string s = "abcdefghijklmnopqrstuvwxyz";
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::string sub;
        for (size_t j = 0; j < s.size(); j += 2) {
            sub += s[j];
        }
        sum += (long)sub.size();
    }
    std::cout << sum << std::endl;
    return 0;
}
