// Benchmark: OOP - method dispatch hot loop (pure C with struct)
#include <stdio.h>

typedef struct Counter {
    int count;
} Counter;

int counterInc(Counter *c) { return ++c->count; }
int counterDec(Counter *c) { return --c->count; }
int counterGet(Counter *c) { return c->count; }
int counterReset(Counter *c) { c->count = 0; return c->count; }

int main() {
    Counter c = {0};
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        sum += counterInc(&c);
        sum += counterDec(&c);
        sum += counterGet(&c);
    }
    printf("%ld\n", sum);
    return 0;
}
