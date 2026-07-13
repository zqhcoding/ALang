// Benchmark: OOP - class instantiation
#include <iostream>

struct Point {
    int x;
    int y;
};

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        Point p;
        p.x = i;
        p.y = i + 1;
        sum += p.x + p.y;
    }
    std::cout << sum << std::endl;
    return 0;
}
