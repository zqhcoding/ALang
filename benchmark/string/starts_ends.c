// Benchmark: String - startsWith/endsWith hot loop
#include <stdio.h>
#include <string.h>

int main() {
    const char *s = "hello world foo bar baz";
    int n = 1000000;
    long sum = 0;
    int slen = strlen(s);
    int startsLen = 5;
    int endsLen = 3;
    for (int i = 0; i < n; i++) {
        if (strncmp(s, "hello", startsLen) == 0) {
            sum += 1;
        }
        if (slen >= endsLen && strcmp(s + slen - endsLen, "baz") == 0) {
            sum += 2;
        }
    }
    printf("%ld\n", sum);
    return 0;
}
