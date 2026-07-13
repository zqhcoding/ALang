// Benchmark: Data structure - dict get/set (pure C with simple hash)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 100

typedef struct Entry {
    int key;
    int val;
    struct Entry *next;
} Entry;

Entry *table[N];

unsigned int hash(int k) {
    return (unsigned int)k % N;
}

void dictPut(int key, int val) {
    unsigned int h = hash(key);
    Entry *e = (Entry *)malloc(sizeof(Entry));
    e->key = key;
    e->val = val;
    e->next = table[h];
    table[h] = e;
}

int dictGet(int key) {
    unsigned int h = hash(key);
    Entry *e = table[h];
    while (e) {
        if (e->key == key) {
            return e->val;
        }
        e = e->next;
    }
    return -1;
}

void dictClear() {
    for (int i = 0; i < N; i++) {
        Entry *e = table[i];
        while (e) {
            Entry *next = e->next;
            free(e);
            e = next;
        }
        table[i] = NULL;
    }
}

int main() {
    int n = 100000;
    long sum = 0;
    for (int i = 0; i < n; i++) {
        memset(table, 0, sizeof(table));
        for (int j = 0; j < 100; j++) {
            dictPut(j, j * 2);
        }
        for (int j = 0; j < 100; j++) {
            sum += dictGet(j);
        }
        dictClear();
    }
    printf("%ld\n", sum);
    return 0;
}
