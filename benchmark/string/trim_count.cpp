// Benchmark: String - trim and count hot loop
#include <iostream>
#include <string>
#include <algorithm>

int countOccur(const std::string &s, const std::string &pat) {
    int count = 0;
    size_t pos = 0;
    while ((pos = s.find(pat, pos)) != std::string::npos) {
        count++;
        pos += pat.size();
    }
    return count;
}

int main() {
    std::string s = "   hello world hello world hello   ";
    int n = 1000000;
    long sum = 0;
    std::string t = s;
    size_t first = t.find_first_not_of(' ');
    size_t last = t.find_last_not_of(' ');
    if (first == std::string::npos) {
        t = "";
    } else {
        t = t.substr(first, last - first + 1);
    }
    for (int i = 0; i < n; i++) {
        sum += (long)t.size();
        sum += countOccur(s, "hello");
    }
    std::cout << sum << std::endl;
    return 0;
}
