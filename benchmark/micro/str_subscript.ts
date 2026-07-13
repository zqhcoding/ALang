// Benchmark: Micro - string subscript (char access) hot loop
function benchStrSubscript(): void {
    const s = "abcdefghij";
    const n = 1000000;
    let sum = 0;
    const slen = s.length;
    for (let i = 0; i < n; i++) {
        const c = s.charAt(i % slen);
        if (c === 'a') {
            sum += 1;
        } else {
            sum += 2;
        }
    }
    console.log(sum);
}

benchStrSubscript();
