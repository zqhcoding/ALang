// Benchmark: GC - pause pressure (cyclic garbage simulation)
#include <stdio.h>
#include <stdlib.h>

struct Node {
    int val;
    struct Node *peer;
};

int main() {
    int n = 100000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        struct Node *a = (struct Node *)malloc(sizeof(struct Node));
        struct Node *b = (struct Node *)malloc(sizeof(struct Node));
        a->val = i;
        b->val = i * 2;
        a->peer = b;
        b->peer = a;
        sum += a->val + b->val;
        a->peer = NULL;
        b->peer = NULL;
        free(a);
        free(b);
    }
    printf("%lld\n", sum);
    return 0;
}
