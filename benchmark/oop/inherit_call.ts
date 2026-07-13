// Benchmark: OOP - inheritance method call
class Base {
    foo(): number { return 1; }
    bar(): number { return 2; }
    baz(): number { return 3; }
}
class Derived extends Base {
    foo(): number { return 10; }
}

function benchInheritCall(): void {
    const d = new Derived();
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        sum += d.foo() + d.bar() + d.baz();
    }
    console.log(sum);
}

benchInheritCall();
