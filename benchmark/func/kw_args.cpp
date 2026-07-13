// Benchmark: Function - keyword arguments
#include <iostream>

int compute(int a, int b, int c) {
    return a + b * 2 + c * 3;
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += compute(i, i, i);
    }
    std::cout << sum << std::endl;
    return 0;
}
