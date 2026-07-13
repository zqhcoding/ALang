// Benchmark: Function - default arguments
function compute(a: number, b: number = 10, c: number = 20): number {
    return a + b + c;
}

function benchDefaultArgs(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += compute(i);
    }
    console.log(sum);
}

benchDefaultArgs();
