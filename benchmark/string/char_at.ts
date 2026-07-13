// Benchmark: String - char access via subscript
function benchCharAt(): void {
    const s = "abcdefghijklmnopqrstuvwxyz";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        for (let j = 0; j < s.length; j++) {
            const c = s.charAt(j);
            if (c === 'a') {
                sum += 1;
            } else {
                sum += 2;
            }
        }
    }
    console.log(sum);
}

benchCharAt();
