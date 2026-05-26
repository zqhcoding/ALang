#include <iostream>
#include <string>
#include <vector>
#include <sstream>

int main() {
    std::string s;
    for (int i = 0; i < 5000; i++) {
        s += "a,";
    }
    s += "a";
    std::vector<std::string> parts;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        parts.push_back(item);
    }
    std::cout << parts.size() << std::endl;
    return 0;
}
