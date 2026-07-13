// Benchmark: GC - throughput
class Node {
    val = 0;
    next: Node | null = null;
}

function benchGcThroughput(): void {
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        const node = new Node();
        node.val = i;
        sum += node.val;
    }
    console.log(sum);
}

benchGcThroughput();
