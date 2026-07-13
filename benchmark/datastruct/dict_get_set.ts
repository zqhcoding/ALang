// Benchmark: Data structure - dict get/set
function benchDictGetSet(): void {
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const d = new Map<number, number>();
        for (let j = 0; j < 100; j++) {
            d.set(j, j * 2);
        }
        for (let j = 0; j < 100; j++) {
            sum += d.get(j)!;
        }
    }
    console.log(sum);
}

benchDictGetSet();
