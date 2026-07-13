// Benchmark: Micro - string truthiness in conditionals
function benchStrTruth(): void {
    const n = 1000000;
    const s = "hello world this is a non-empty test string";
    let count = 0;
    for (let i = 0; i < n; i++) {
        if (s.length > 0) {
            count++;
        }
    }
    console.log(count);
}

benchStrTruth();
