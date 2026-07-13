// Benchmark: Loop - for-array sum
#include <stdio.h>

int main() {
    int arr[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    int n = 100000;
    long total = 0;
    int alen = sizeof(arr) / sizeof(arr[0]);
    for (int i = 0; i < n; i++) {
        long s = 0;
        for (int j = 0; j < alen; j++) {
            s += arr[j];
        }
        total += s;
    }
    printf("%ld\n", total);
    return 0;
}
