// Benchmark: Builtin - type() on a user-class instance plus name compare
class Cell {}

function benchTypeObject(): void {
    const n = 1000000;
    const obj = new Cell();
    let hits = 0;
    for (let i = 0; i < n; i++) {
        const t = obj.constructor.name;
        if (t === "Cell") {
            hits++;
        }
    }
    console.log(hits);
}

benchTypeObject();
