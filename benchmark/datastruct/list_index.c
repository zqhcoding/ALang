// Benchmark: Data structure - list index access (pure C with dynamic array)
#include <stdio.h>
#include <stdlib.h>

int main() {
    int *arr = (int *)malloc(1000 * sizeof(int));
    for (int i = 0; i < 1000; i++) {
        arr[i] = i;
    }
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 1000; j++) {
            sum += arr[j];
        }
    }
    printf("%ld\n", sum);
    free(arr);
    return 0;
}
