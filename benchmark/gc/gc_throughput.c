// Benchmark: GC - throughput
#include <stdio.h>
#include <stdlib.h>

struct Node {
    int val;
    struct Node *next;
};

int main() {
    int n = 1000000;
    long long sum = 0;
    for (int i = 0; i < n; i++) {
        struct Node *node = (struct Node *)malloc(sizeof(struct Node));
        node->val = i;
        node->next = NULL;
        sum += node->val;
        free(node);
    }
    printf("%lld\n", sum);
    return 0;
}
