// Benchmark: Function - local recursion (sum of digits)
function sumDigits(n: number): number {
    if (n === 0) {
        return 0;
    }
    return (n % 10) + sumDigits(Math.floor(n / 10));
}

function benchRecursiveLocal(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 1; i < n; i++) {
        sum += sumDigits(i);
    }
    console.log(sum);
}

benchRecursiveLocal();
