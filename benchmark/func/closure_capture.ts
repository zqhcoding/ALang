// Benchmark: Function - closure capture and invocation
function makeAdder(n: number): (x: number) => number {
    return (x: number): number => x + n;
}

function benchClosureCapture(): void {
    const add5 = makeAdder(5);
    const add10 = makeAdder(10);
    const add20 = makeAdder(20);
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += add5(i) + add10(i) + add20(i);
    }
    console.log(sum);
}

benchClosureCapture();
