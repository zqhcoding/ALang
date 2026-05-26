function benchReverse(): void {
    let s = "abcdefghij".repeat(1000);
    let result = s.split("").reverse().join("");
    console.log(result.length);
}

benchReverse();
