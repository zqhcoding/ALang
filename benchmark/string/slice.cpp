#include <iostream>
#include <string>

int main() {
    std::string s;
    for (int i = 0; i < 1000; i++) {
        s += "abcdefghij";
    }
    std::string result;
    for (size_t i = 0; i < s.length(); i += 2) {
        result += s[i];
    }
    std::cout << result.length() << std::endl;
    return 0;
}
