// Benchmark: Micro - integer binary operations hot loop
function benchBinopInt(): void {
    const n = 1000000;
    let a = 0, b = 0, c = 0, d = 0, e = 0;
    for (let i = 0; i < n; i++) {
        a += i;
        b -= i;
        c += i * 2;
        d += i % 7;
        e += Math.trunc(i / 3);
    }
    console.log(a + b + c + d + e);
}

benchBinopInt();
