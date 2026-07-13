// Benchmark: Builtin - len attribute on various types
function benchLenAttr(): void {
    const arr = [1, 2, 3, 4, 5];
    const s = "hello world";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += arr.length;
        sum += s.length;
    }
    console.log(sum);
}

benchLenAttr();
