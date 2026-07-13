// Benchmark: String - startsWith/endsWith hot loop
#include <iostream>
#include <string>

int main() {
    std::string s = "hello world foo bar baz";
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        if (s.compare(0, 5, "hello") == 0) {
            sum += 1;
        }
        if (s.size() >= 3 && s.compare(s.size() - 3, 3, "baz") == 0) {
            sum += 2;
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
