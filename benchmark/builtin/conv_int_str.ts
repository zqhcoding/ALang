// Benchmark: Builtin - int<->str conversion
function benchConvIntStr(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const s = String(i);
        sum += s.length;
    }
    console.log(sum);
}

benchConvIntStr();
