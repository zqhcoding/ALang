// Benchmark: Micro - local variable load/store hot loop
function benchLocalLoadStore(): void {
    const n = 1000000;
    let a = 1, b = 2, c = 3, d = 4, e = 5;
    for (let i = 0; i < n; i++) {
        const t = a;
        a = b;
        b = c;
        c = d;
        d = e;
        e = t;
    }
    console.log(a + b + c + d + e);
}

benchLocalLoadStore();
