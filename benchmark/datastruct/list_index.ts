// Benchmark: Data structure - list index access
function benchListIndex(): void {
    const arr: number[] = [];
    for (let i = 0; i < 1000; i++) {
        arr.push(i);
    }
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        for (let j = 0; j < 1000; j++) {
            sum += arr[j];
        }
    }
    console.log(sum);
}

benchListIndex();
