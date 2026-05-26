#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    int n = 1000;
    const char *part = "abcdefghij";
    size_t part_len = strlen(part);
    size_t total_len = n * part_len;
    char *s = malloc(total_len + 1);
    for (int i = 0; i < n; i++) {
        memcpy(s + i * part_len, part, part_len);
    }
    s[total_len] = '\0';
    for (size_t i = 0; i < total_len / 2; i++) {
        char tmp = s[i];
        s[i] = s[total_len - 1 - i];
        s[total_len - 1 - i] = tmp;
    }
    printf("%zu\n", strlen(s));
    free(s);
    return 0;
}
