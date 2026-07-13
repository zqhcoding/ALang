// Benchmark: Micro - float binary operations hot loop
function benchBinopFloat(): void {
    const n = 1000000;
    let a = 0.0, b = 0.0, c = 0.0, d = 0.0;
    for (let i = 0; i < n; i++) {
        a += 1.5;
        b -= 0.5;
        c += 2.0 * 3.14;
        d += i / 3.0;
    }
    console.log((a + b + c + d).toFixed(6));
}

benchBinopFloat();
