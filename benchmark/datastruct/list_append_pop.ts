// Benchmark: Data structure - list append and pop
function benchListAppendPop(): void {
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const arr: number[] = [];
        for (let j = 0; j < 100; j++) {
            arr.push(j);
        }
        while (arr.length > 0) {
            sum += arr.pop()!;
        }
    }
    console.log(sum);
}

benchListAppendPop();
