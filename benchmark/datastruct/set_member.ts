// Benchmark: Data structure - set membership test
function benchSetMember(): void {
    const s = new Set<number>();
    for (let i = 0; i < 1000; i++) {
        s.add(i);
    }
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        for (let j = 0; j < 1000; j++) {
            if (s.has(j)) {
                sum++;
            }
        }
    }
    console.log(sum);
}

benchSetMember();
