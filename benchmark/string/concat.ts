function benchConcat(): void {
    let s = "";
    for (let i = 0; i < 10000; i++) {
        s += "a";
    }
    console.log(s.length);
}

benchConcat();
