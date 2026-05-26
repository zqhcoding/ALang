function benchSplit(): void {
    let s = "a,".repeat(5000) + "a";
    let parts = s.split(",");
    console.log(parts.length);
}

benchSplit();
