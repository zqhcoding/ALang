// Benchmark: Type annotation - annotation check overhead
function add(a: number, b: number): number {
    return a + b;
}

function benchAnnotCheck(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += add(i, i + 1);
    }
    console.log(sum);
}

benchAnnotCheck();
