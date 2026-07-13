# Benchmark: String - char access via subscript (validates T5)
function bench_char_at() {
    s = "abcdefghijklmnopqrstuvwxyz"
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        j = 0 : int
        while j < 26 {
            c = s[j]
            if c == "a" {
                sum = sum + 1
            } else {
                sum = sum + 2
            }
            j = j + 1
        }
        i = i + 1
    }
    <: sum
}
bench_char_at()
