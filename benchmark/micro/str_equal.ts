// Benchmark: Micro - string equality compare hot loop (local vs constant)
function benchStrEqual(): void {
    const n = 1000000;
    const s = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
    const tag = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
    let hits = 0;
    for (let i = 0; i < n; i++) {
        if (s === tag) {
            hits++;
        }
    }
    console.log(hits);
}

benchStrEqual();
