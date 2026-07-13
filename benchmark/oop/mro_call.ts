// Benchmark: OOP - multiple inheritance MRO call
// TypeScript doesn't support multiple class inheritance, simulate with composition
class A {
    common(): number { return 1; }
    onlyA(): number { return 10; }
}
class B {
    common(): number { return 2; }
    onlyB(): number { return 20; }
}
class C extends A {
    b = new B();
    onlyB(): number { return this.b.onlyB(); }
    ownMethod(): number { return 100; }
}

function benchMroCall(): void {
    const c = new C();
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += c.common() + c.onlyA() + c.onlyB() + c.ownMethod();
    }
    console.log(sum);
}

benchMroCall();
