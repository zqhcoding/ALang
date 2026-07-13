// Benchmark: Micro - compare and conditional jump hot loop
function benchCmpJump(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        if (i % 2 === 0) {
            sum += 1;
        } else {
            if (i % 3 === 0) {
                sum += 2;
            } else {
                sum += 3;
            }
        }
    }
    console.log(sum);
}

benchCmpJump();
