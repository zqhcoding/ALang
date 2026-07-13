// Benchmark: Micro - compare and conditional jump hot loop
#include <stdio.h>

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        if (i % 2 == 0) {
            sum += 1;
        } else {
            if (i % 3 == 0) {
                sum += 2;
            } else {
                sum += 3;
            }
        }
    }
    printf("%ld\n", sum);
    return 0;
}
