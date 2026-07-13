// Benchmark: Builtin - len attribute on various types
#include <stdio.h>
#include <string.h>

int main() {
    int arr[] = {1, 2, 3, 4, 5};
    const char *s = "hello world";
    int n = 1000000;
    long sum = 0;
    int alen = sizeof(arr) / sizeof(arr[0]);
    int slen = strlen(s);
    for (int i = 0; i < n; i++) {
        sum += alen;
        sum += slen;
    }
    printf("%ld\n", sum);
    return 0;
}
