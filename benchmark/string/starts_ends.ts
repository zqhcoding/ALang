// Benchmark: String - startsWith/endsWith hot loop
function benchStartsEnds(): void {
    const s = "hello world foo bar baz";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        if (s.startsWith("hello")) {
            sum += 1;
        }
        if (s.endsWith("baz")) {
            sum += 2;
        }
    }
    console.log(sum);
}

benchStartsEnds();
