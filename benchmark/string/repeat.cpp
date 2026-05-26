#include <iostream>
#include <string>

int main() {
    std::string s;
    for (int i = 0; i < 5000; i++) {
        s += "abc";
    }
    std::cout << s.length() << std::endl;
    return 0;
}
