// Benchmark: Heavy computation (nested loops + arithmetic)
function benchHeavy(): void {
    const n = 500;
    let result = 0.0;
    for (let i = 0; i < n; i++) {
        for (let j = 0; j < n; j++) {
            result += (i * j) / (i + j + 1.0);
        }
    }
    console.log(result.toFixed(6));
}

benchHeavy();
