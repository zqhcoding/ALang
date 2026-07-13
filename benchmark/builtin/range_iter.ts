// Benchmark: Builtin - range iteration
function benchRangeIter(): void {
    const n = 10000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        for (let j = 0; j < 100; j++) {
            sum += j;
        }
    }
    console.log(sum);
}

benchRangeIter();
