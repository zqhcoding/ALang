// Benchmark: Micro - string truthiness in conditionals
#include <iostream>
#include <cstring>

int main() {
    int n = 1000000;
    const char *s = "hello world this is a non-empty test string";
    long count = 0;
    for (int i = 0; i < n; i++) {
        if (s[0] != '\0') {
            count++;
        }
    }
    std::cout << count << std::endl;
    return 0;
}
