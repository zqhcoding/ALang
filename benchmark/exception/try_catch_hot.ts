// Benchmark: Exception - try/catch in hot loop
function riskyCompute(n: number): number {
    if (n % 100 === 0) {
        throw new Error("divisible by 100");
    }
    return n * 2;
}

function benchTryCatchHot(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 1; i < n; i++) {
        try {
            sum += riskyCompute(i);
        } catch (e) {
            sum += 1;
        }
    }
    console.log(sum);
}

benchTryCatchHot();
