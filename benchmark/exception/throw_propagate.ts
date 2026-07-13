// Benchmark: Exception - throw propagation through call stack
function level3(n: number): number {
    if (n < 0) {
        throw new Error("negative");
    }
    return n;
}
function level2(n: number): number {
    return level3(n) * 2;
}
function level1(n: number): number {
    return level2(n) + 1;
}

function benchThrowPropagate(): void {
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        try {
            sum += level1(i);
            sum += level1(-1);
        } catch (e) {
            sum += 1;
        }
    }
    console.log(sum);
}

benchThrowPropagate();
