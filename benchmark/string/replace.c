#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static char* str_replace(const char *str, const char *old, const char *new_str) {
    int count = 0;
    const char *p = str;
    size_t old_len = strlen(old);
    size_t new_len = strlen(new_str);
    while ((p = strstr(p, old)) != NULL) {
        count++;
        p += old_len;
    }
    size_t str_len = strlen(str);
    size_t result_len = str_len + count * (new_len - old_len);
    char *result = malloc(result_len + 1);
    char *dst = result;
    p = str;
    while (*p) {
        if (strncmp(p, old, old_len) == 0) {
            memcpy(dst, new_str, new_len);
            dst += new_len;
            p += old_len;
        } else {
            *dst++ = *p++;
        }
    }
    *dst = '\0';
    return result;
}

int main() {
    int n = 5000;
    char *s = malloc(n * 2 + 1);
    for (int i = 0; i < n; i++) {
        s[i * 2] = 'a';
        s[i * 2 + 1] = 'b';
    }
    s[n * 2] = '\0';
    char *result = str_replace(s, "a", "aa");
    printf("%zu\n", strlen(result));
    free(s);
    free(result);
    return 0;
}
