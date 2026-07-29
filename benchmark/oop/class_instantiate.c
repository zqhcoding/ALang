// Benchmark: OOP - class instantiation (pure C with struct)
#include <stdio.h>

typedef struct Point {
    int x;
    int y;
} Point;

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        Point p;
        p.x = i;
        p.y = i + 1;
        sum += p.x + p.y;
    }
    printf("%lld\n", sum);
    return 0;
}
