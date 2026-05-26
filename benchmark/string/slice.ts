function benchSlice(): void {
    let s = "abcdefghij".repeat(1000);
    let result = "";
    for (let i = 0; i < s.length; i += 2) {
        result += s[i];
    }
    console.log(result.length);
}

benchSlice();
