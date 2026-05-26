function benchRepeat(): void {
    let s = "abc".repeat(5000);
    console.log(s.length);
}

benchRepeat();
