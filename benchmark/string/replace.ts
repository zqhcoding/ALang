function benchReplace(): void {
    let s = "ab".repeat(5000);
    let result = s.replaceAll("a", "aa");
    console.log(result.length);
}

benchReplace();
