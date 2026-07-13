// Benchmark: Micro - float binary operations hot loop
#include <iostream>
#include <iomanip>

int main() {
    int n = 1000000;
    double a = 0.0, b = 0.0, c = 0.0, d = 0.0;
    for (int i = 0; i < n; i++) {
        a += 1.5;
        b -= 0.5;
        c += 2.0 * 3.14;
        d += i / 3.0;
    }
    std::cout << std::fixed << std::setprecision(6) << a + b + c + d << std::endl;
    return 0;
}
