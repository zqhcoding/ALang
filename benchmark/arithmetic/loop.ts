// Benchmark: Loop performance (integer iteration)
function benchLoop(): void {
    const n = 1000000;
    let sum = 0;
    let i = 0;
    while (i < n) {
        sum += i;
        i++;
    }
    console.log(sum);
}

benchLoop();
