// Benchmark: Slice - multi-return value destructuring
function pairReturn(a: number, b: number): [number, number] {
    return [a, b];
}

function benchMultiAssign(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const [x, y] = pairReturn(i, i + 1);
        sum += x + y;
    }
    console.log(sum);
}

benchMultiAssign();
