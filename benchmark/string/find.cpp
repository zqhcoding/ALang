#include <iostream>
#include <string>

int main() {
    std::string s(10000, 'a');
    s += "xyz";
    std::cout << s.find("xyz") << std::endl;
    return 0;
}
