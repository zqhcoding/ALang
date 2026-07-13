// Benchmark: Function - keyword arguments
function compute(a: number, b: number, c: number): number {
    return a + b * 2 + c * 3;
}

function benchKwArgs(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += compute(i, i, i);
    }
    console.log(sum);
}

benchKwArgs();
