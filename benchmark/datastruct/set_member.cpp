// Benchmark: Data structure - set membership test
#include <iostream>
#include <unordered_set>

int main() {
    std::unordered_set<int> s;
    for (int i = 0; i < 1000; i++) {
        s.insert(i);
    }
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < 1000; j++) {
            if (s.find(j) != s.end()) {
                sum++;
            }
        }
    }
    std::cout << sum << std::endl;
    return 0;
}
