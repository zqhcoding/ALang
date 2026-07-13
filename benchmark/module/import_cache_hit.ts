// Benchmark: Module - cross-module function call overhead
function add(a: number, b: number): number { return a + b; }
function multiply(a: number, b: number): number { return a * b; }

function benchImportCacheHit(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += add(i, i + 1);
        sum += multiply(i, 2);
    }
    console.log(sum);
}

benchImportCacheHit();
