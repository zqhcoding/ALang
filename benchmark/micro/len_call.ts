// Benchmark: Micro - len() call hot loop
function benchLenCall(): void {
    const arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10];
    const s = "hello world";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += arr.length + s.length;
    }
    console.log(sum);
}

benchLenCall();
