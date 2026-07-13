// Benchmark: Slice - array copy via slicing
function benchSliceCopy(): void {
    const arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20];
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const s = arr.slice(0, 10);
        sum += s.length;
    }
    console.log(sum);
}

benchSliceCopy();
