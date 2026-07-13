// Benchmark: Data structure - set membership test (pure C with bitmap)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main() {
    unsigned char *bitmap = (unsigned char *)calloc(128, 1);  // 1024 bits
    for (int i = 0; i < 1000; i++) {
        bitmap[i / 8] |= (1 << (i % 8));
    }
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 1000; j++) {
            if (bitmap[j / 8] & (1 << (j % 8))) {
                sum++;
            }
        }
    }
    printf("%ld\n", sum);
    free(bitmap);
    return 0;
}
