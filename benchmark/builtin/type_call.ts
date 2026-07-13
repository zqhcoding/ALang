// Benchmark: Builtin - type() call in hot loop
function benchTypeCall(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const t1 = typeof i;
        const t2 = typeof "hello";
        const t3 = typeof 3.14;
        if (t1 === t2) {
            sum += 1;
        } else {
            sum += 2;
        }
    }
    console.log(sum);
}

benchTypeCall();
