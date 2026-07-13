// Benchmark: Slice - string step slicing
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    const char *s = "abcdefghijklmnopqrstuvwxyz";
    int n = 1000000;
    long sum = 0;
    int slen = strlen(s);
    for (int i = 0; i < n; i++) {
        int sublen = (slen + 1) / 2;
        char *sub = (char *)malloc(sublen + 1);
        int idx = 0;
        for (int j = 0; j < slen; j += 2) {
            sub[idx++] = s[j];
        }
        sub[idx] = '\0';
        sum += strlen(sub);
        free(sub);
    }
    printf("%ld\n", sum);
    return 0;
}
