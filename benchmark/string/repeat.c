#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    const char *base = "abc";
    int n = 5000;
    size_t base_len = strlen(base);
    char *result = malloc(n * base_len + 1);
    for (int i = 0; i < n; i++) {
        memcpy(result + i * base_len, base, base_len);
    }
    result[n * base_len] = '\0';
    printf("%zu\n", strlen(result));
    free(result);
    return 0;
}
