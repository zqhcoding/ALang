// Benchmark: GC - pause pressure (cyclic garbage simulation)
class Node {
    val = 0;
    peer: Node | null = null;
}

function benchGcPause(): void {
    const n = 100000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const a = new Node();
        const b = new Node();
        a.val = i;
        b.val = i * 2;
        a.peer = b;
        b.peer = a;
        sum += a.val + b.val;
    }
    console.log(sum);
}

benchGcPause();
