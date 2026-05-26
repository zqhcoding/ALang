// Benchmark: Comprehensive Recursion
// Tests 4 recursion patterns against A-Lang benchmark

function hanoiMoves(n: number): number {
    if (n === 1) return 1;
    return hanoiMoves(n - 1) + 1 + hanoiMoves(n - 1);
}

function collatzSteps(n: number): number {
    if (n === 1) return 0;
    if (n % 2 === 0) return 1 + collatzSteps(Math.floor(n / 2));
    return 1 + collatzSteps(3 * n + 1);
}

function sumCollatz(limit: number): number {
    let total = 0;
    for (let i = 1; i <= limit; i++) {
        total += collatzSteps(i);
    }
    return total;
}

function gcd(a: number, b: number): number {
    if (b === 0) return a;
    return gcd(b, a % b);
}

function sumGcd(limit: number): number {
    let total = 0;
    for (let i = 1; i <= limit; i++) {
        total += gcd(i * 181 + 7, i * 257 + 11);
    }
    return total;
}

function treeSum(depth: number, val: number): number {
    if (depth === 0) return val;
    return treeSum(depth - 1, val * 2 + 1) + treeSum(depth - 1, val * 3 + 2);
}

console.log(`${hanoiMoves(21)}${sumCollatz(200)}${sumGcd(1000)}${treeSum(12, 1)}`);
