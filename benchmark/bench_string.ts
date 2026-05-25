// Benchmark: String concatenation in loop
function benchString(): void {
    let s = "";
    let i = 0;
    while (i < 10000) {
        s += "a";
        i++;
    }
    console.log(s.length);
}

benchString();
