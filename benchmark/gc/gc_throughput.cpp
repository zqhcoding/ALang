// Benchmark: GC - throughput
#include <iostream>

struct Node {
    int val;
    Node *next;
};

int main() {
    int n = 1000000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        Node *node = new Node();
        node->val = i;
        node->next = nullptr;
        sum += node->val;
        delete node;
    }
    std::cout << sum << std::endl;
    return 0;
}
