// Benchmark: GC - pause pressure (cyclic garbage simulation)
#include <iostream>

struct Node {
    int val;
    Node *peer;
};

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        Node *a = new Node();
        Node *b = new Node();
        a->val = i;
        b->val = i * 2;
        a->peer = b;
        b->peer = a;
        sum += a->val + b->val;
        a->peer = nullptr;
        b->peer = nullptr;
        delete a;
        delete b;
    }
    std::cout << sum << std::endl;
    return 0;
}
