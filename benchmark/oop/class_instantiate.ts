// Benchmark: OOP - class instantiation
class Point {
    x = 0;
    y = 0;
    init(x: number, y: number): void {
        this.x = x;
        this.y = y;
    }
    getX(): number { return this.x; }
    getY(): number { return this.y; }
}

function benchClassInstantiate(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const p = new Point();
        p.init(i, i + 1);
        sum += p.getX() + p.getY();
    }
    console.log(sum);
}

benchClassInstantiate();
