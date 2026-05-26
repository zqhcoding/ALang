#include <stdio.h>
#include <string.h>
#include <stdlib.h>

int main() {
    int n = 10000;
    char *s = malloc(n + 4);
    memset(s, 'a', n);
    memcpy(s + n, "xyz", 4);
    char *p = strstr(s, "xyz");
    printf("%ld\n", p - s);
    free(s);
    return 0;
}
