// Benchmark: String - char access via subscript
#include <stdio.h>
#include <string.h>

int main() {
    const char *s = "abcdefghijklmnopqrstuvwxyz";
    int n = 1000000;
    long sum = 0;
    int slen = strlen(s);
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < slen; j++) {
            char c = s[j];
            if (c == 'a') {
                sum += 1;
            } else {
                sum += 2;
            }
        }
    }
    printf("%ld\n", sum);
    return 0;
}
