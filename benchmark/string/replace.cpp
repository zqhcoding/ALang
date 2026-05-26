#include <iostream>
#include <string>

static std::string str_replace(const std::string& str, const std::string& old_str, const std::string& new_str) {
    std::string result;
    size_t pos = 0, last = 0;
    while ((pos = str.find(old_str, last)) != std::string::npos) {
        result.append(str, last, pos - last);
        result.append(new_str);
        last = pos + old_str.length();
    }
    result.append(str, last, str.length() - last);
    return result;
}

int main() {
    std::string s;
    for (int i = 0; i < 5000; i++) {
        s += "ab";
    }
    std::string result = str_replace(s, "a", "aa");
    std::cout << result.length() << std::endl;
    return 0;
}
