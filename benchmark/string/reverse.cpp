#include <iostream>
#include <string>
#include <algorithm>

int main() {
    std::string s;
    for (int i = 0; i < 1000; i++) {
        s += "abcdefghij";
    }
    std::reverse(s.begin(), s.end());
    std::cout << s.length() << std::endl;
    return 0;
}
