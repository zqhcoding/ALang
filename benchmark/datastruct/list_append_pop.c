// Benchmark: Data structure - list append and pop (pure C with dynamic array)
#include <stdio.h>
#include <stdlib.h>

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        int *arr = (int *)malloc(100 * sizeof(int));
        int len = 0;
        for (int j = 0; j < 100; j++) {
            arr[len++] = j;
        }
        while (len > 0) {
            sum += arr[--len];
        }
        free(arr);
    }
    printf("%ld\n", sum);
    return 0;
}
