// Benchmark: Micro - integer binary operations hot loop
public class binop_int {
    public static void main(String[] args) {
        int n = 1000000;
        long a = 0, b = 0, c = 0, d = 0, e = 0;
        for (int i = 0; i < n; i++) {
            a += i;
            b -= i;
            c += i * 2;
            d += i % 7;
            e += i / 3;
        }
        System.out.println(a + b + c + d + e);
    }
}
