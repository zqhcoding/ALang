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
    size_t slice_len = (total_len + 1) / 2;
    char *slice = malloc(slice_len + 1);
    for (size_t i = 0, j = 0; i < total_len; i += 2, j++) {
        slice[j] = s[i];
    }
    slice[slice_len] = '\0';
    printf("%zu\n", strlen(slice));
    free(s);
    free(slice);
    return 0;
}
