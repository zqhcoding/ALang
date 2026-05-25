// Benchmark: Mutual Recursion (cross-function calls)
#include <iostream>

int mutual2_f(int k, int n) {
    if (n <= 0) return 0;
    return mutual2_f((k + 1) % 2, n - 1) + 1;
}

int mutual3_f(int k, int n) {
    if (n <= 0) return 0;
    return mutual3_f((k + 1) % 3, n - 1) + 1;
}

int mutual4_f(int k, int n) {
    if (n <= 0) return 0;
    return mutual4_f((k + 1) % 4, n - 1) + 1;
}

int mutual5_f(int k, int n) {
    if (n <= 0) return 0;
    return mutual5_f((k + 1) % 5, n - 1) + 1;
}

int mutual10_f(int k, int n) {
    if (n <= 0) return 0;
    return mutual10_f((k + 1) % 10, n - 1) + 1;
}

int main() {
    int r2 = 0;
    for (int i = 0; i < 5000; i++) {
        r2 += mutual2_f(0, 20);
    }
    int r3 = 0;
    for (int i = 0; i < 3333; i++) {
        r3 += mutual3_f(0, 20);
    }
    int r4 = 0;
    for (int i = 0; i < 2500; i++) {
        r4 += mutual4_f(0, 20);
    }
    int r5 = 0;
    for (int i = 0; i < 2000; i++) {
        r5 += mutual5_f(0, 20);
    }
    int r10 = 0;
    for (int i = 0; i < 1000; i++) {
        r10 += mutual10_f(0, 20);
    }
    std::cout << r2 << r3 << r4 << r5 << r10 << std::endl;
    return 0;
}
