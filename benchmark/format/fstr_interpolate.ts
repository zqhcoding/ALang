// Benchmark: Format - string interpolation
function benchFstrInterpolate(): void {
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const s = `val=${i}, dbl=${i * 2}, half=${Math.floor(i / 2)}`;
        sum += s.length;
    }
    console.log(sum);
}

benchFstrInterpolate();
