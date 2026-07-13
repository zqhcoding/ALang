// Benchmark: Type annotation - parametric type annotation
function processList(items: number[]): number {
    let sum = 0;
    for (const x of items) {
        sum += x;
    }
    return sum;
}

function benchParametricType(): void {
    const arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10];
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += processList(arr);
    }
    console.log(sum);
}

benchParametricType();
