// Benchmark: Builtin - type() call in hot loop
#include <iostream>
#include <string>

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        std::string t1 = "int";
        std::string t2 = "str";
        std::string t3 = "float";
        if (t1 == t2) {
            sum += 1;
        } else {
            sum += 2;
        }
        (void)t3;
    }
    std::cout << sum << std::endl;
    return 0;
}
