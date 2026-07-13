// Benchmark: Function - local recursion (sum of digits)
#include <iostream>

int sumDigits(int n) {
    if (n == 0) {
        return 0;
    }
    return (n % 10) + sumDigits(n / 10);
}

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 1; i < n; i++) {
        sum += sumDigits(i);
    }
    std::cout << sum << std::endl;
    return 0;
}
