// Benchmark: Micro - local variable load/store hot loop
public class local_load_store {
    public static void main(String[] args) {
        int n = 1000000;
        long a = 1, b = 2, c = 3, d = 4, e = 5;
        for (int i = 0; i < n; i++) {
            long t = a;
            a = b;
            b = c;
            c = d;
            d = e;
            e = t;
        }
        System.out.println(a + b + c + d + e);
    }
}
