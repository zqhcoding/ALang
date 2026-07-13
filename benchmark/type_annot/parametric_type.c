// Benchmark: Type annotation - parametric type annotation (pure C with array)
#include <stdio.h>

int processList(const int *items, int len) {
    long sum = 0;
    for (int i = 0; i < len; i++) {
        sum += items[i];
    }
    return sum;
}

int main() {
    int arr[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += processList(arr, 10);
    }
    printf("%ld\n", sum);
    return 0;
}
