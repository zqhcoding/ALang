function benchUpper(): void {
    let s = "a".repeat(10000);
    let result = s.toUpperCase();
    console.log(result.length);
}

benchUpper();
