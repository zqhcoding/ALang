// Benchmark: String - char access via subscript
#include <iostream>
#include <string>

int main() {
    std::string s = "abcdefghijklmnopqrstuvwxyz";
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (size_t j = 0; j < s.size(); j++) {
            char c = s[j];
            if (c == 'a') {
                sum += 1;
            } else {
                sum += 2;
            }
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
