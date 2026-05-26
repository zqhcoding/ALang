#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

int main() {
    int n = 10000;
    char *s = malloc(n + 1);
    memset(s, 'a', n);
    s[n] = '\0';
    for (int i = 0; i < n; i++) {
        s[i] = toupper((unsigned char)s[i]);
    }
    printf("%zu\n", strlen(s));
    free(s);
    return 0;
}
