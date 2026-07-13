// Benchmark: Function - default arguments
#include <iostream>

int compute(int a, int b = 10, int c = 20) {
    return a + b + c;
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += compute(i);
    }
    std::cout << sum << std::endl;
    return 0;
}
