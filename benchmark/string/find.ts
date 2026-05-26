function benchFind(): void {
    let s = "a".repeat(10000) + "xyz";
    console.log(s.indexOf("xyz"));
}

benchFind();
