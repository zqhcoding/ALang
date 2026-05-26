#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    int n = 10000;
    char *s = malloc(n + 1);
    s[0] = '\0';
    for (int i = 0; i < n; i++) {
        s[i] = 'a';
        s[i + 1] = '\0';
    }
    printf("%d\n", (int)strlen(s));
    free(s);
    return 0;
}
