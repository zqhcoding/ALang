#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    int n = 5000;
    size_t len = n * 2 + 1;
    char *s = malloc(len + 1);
    for (int i = 0; i < n; i++) {
        s[i * 2] = 'a';
        s[i * 2 + 1] = ',';
    }
    s[n * 2] = 'a';
    s[len] = '\0';
    int count = 1;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == ',') count++;
    }
    printf("%d\n", count);
    free(s);
    return 0;
}
