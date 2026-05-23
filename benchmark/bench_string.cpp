// Benchmark: String concatenation in loop (uses std::string like A-Lang/Python)
#include <iostream>
#include <string>

int main() {
    std::string s;
    for (int i = 0; i < 10000; i++) {
        s += "a";
    }
    std::cout << s.length() << std::endl;
    return 0;
}