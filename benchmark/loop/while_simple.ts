// Benchmark: Loop - simple while loop with arithmetic
function benchWhileSimple(): void {
    const n = 2000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += i * 2 - 1;
    }
    console.log(sum);
}

benchWhileSimple();
