// Benchmark: Loop - for-range N
function benchForRangeN(): void {
    const n = 10000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += i;
    }
    console.log(sum);
}

benchForRangeN();
