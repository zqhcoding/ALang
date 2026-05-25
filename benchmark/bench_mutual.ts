// Benchmark: Mutual Recursion (cross-function calls)
function mutual2F(k: number, n: number): number {
    if (n <= 0) return 0;
    return mutual2F((k + 1) % 2, n - 1) + 1;
}

function mutual3F(k: number, n: number): number {
    if (n <= 0) return 0;
    return mutual3F((k + 1) % 3, n - 1) + 1;
}

function mutual4F(k: number, n: number): number {
    if (n <= 0) return 0;
    return mutual4F((k + 1) % 4, n - 1) + 1;
}

function mutual5F(k: number, n: number): number {
    if (n <= 0) return 0;
    return mutual5F((k + 1) % 5, n - 1) + 1;
}

function mutual10F(k: number, n: number): number {
    if (n <= 0) return 0;
    return mutual10F((k + 1) % 10, n - 1) + 1;
}

let r2 = 0;
for (let i = 0; i < 5000; i++) {
    r2 += mutual2F(0, 20);
}
let r3 = 0;
for (let i = 0; i < 3333; i++) {
    r3 += mutual3F(0, 20);
}
let r4 = 0;
for (let i = 0; i < 2500; i++) {
    r4 += mutual4F(0, 20);
}
let r5 = 0;
for (let i = 0; i < 2000; i++) {
    r5 += mutual5F(0, 20);
}
let r10 = 0;
for (let i = 0; i < 1000; i++) {
    r10 += mutual10F(0, 20);
}

console.log(`${r2}${r3}${r4}${r5}${r10}`);
