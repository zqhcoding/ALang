// Benchmark: Slice - array copy via slicing (pure C with memcpy)
#include <stdio.h>
#include <string.h>

int main() {
    int arr[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    int n = 1000000;
    long sum = 0;
    int s[10];
    for (int i = 0; i < n; i++) {
        memcpy(s, arr, 10 * sizeof(int));
        sum += 10;
    }
    printf("%ld\n", sum);
    return 0;
}
