// Benchmark: Slice - string step slicing
function benchSliceStep(): void {
    const s = "abcdefghijklmnopqrstuvwxyz";
    const n = 1000000;
    let sum = 0;
    for (let i = 0; i < n; i++) {
        let sub = "";
        for (let j = 0; j < s.length; j += 2) {
            sub += s[j];
        }
        sum += sub.length;
    }
    console.log(sum);
}

benchSliceStep();
