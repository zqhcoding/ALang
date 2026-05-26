#include <iostream>
#include <string>
#include <algorithm>
#include <cctype>

int main() {
    std::string s(10000, 'a');
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    std::cout << s.length() << std::endl;
    return 0;
}
