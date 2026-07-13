// Benchmark: String - trim and count hot loop (pure C)
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int countOccur(const char *s, const char *pat) {
    int count = 0;
    const char *p = s;
    int plen = strlen(pat);
    while ((p = strstr(p, pat)) != NULL) {
        count++;
        p += plen;
    }
    return count;
}

int main() {
    const char *s = "   hello world hello world hello   ";
    int n = 1000000;
    long sum = 0;
    int slen = strlen(s);
    int start = 0;
    while (start < slen && (s[start] == ' ')) start++;
    int end = slen - 1;
    while (end >= start && (s[end] == ' ')) end--;
    int tlen = end - start + 1;
    for (int i = 0; i < n; i++) {
        sum += tlen;
        sum += countOccur(s, "hello");
    }
    printf("%ld\n", sum);
    return 0;
}
