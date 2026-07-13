// Benchmark: OOP - method dispatch hot loop
class Counter {
    count = 0;
    inc(): number { return ++this.count; }
    dec(): number { return --this.count; }
    get(): number { return this.count; }
    reset(): number { this.count = 0; return this.count; }
}

function benchMethodDispatch(): void {
    const c = new Counter();
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += c.inc();
        sum += c.dec();
        sum += c.get();
    }
    console.log(sum);
}

benchMethodDispatch();
