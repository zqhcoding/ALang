// Benchmark: String - trim and count hot loop
function benchTrimCount(): void {
    const s = "   hello world hello world hello   ";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const t = s.trim();
        let count = 0;
        let idx = 0;
        while ((idx = s.indexOf("hello", idx)) >= 0) {
            count++;
            idx += 5;
        }
        sum += t.length + count;
    }
    console.log(sum);
}

benchTrimCount();
