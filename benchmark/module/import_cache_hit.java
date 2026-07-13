// Benchmark: Module - cross-module function call overhead
public class import_cache_hit {
    static int add(int a, int b) { return a + b; }
    static int multiply(int a, int b) { return a * b; }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += add(i, i + 1);
            sum += multiply(i, 2);
        }
        System.out.println(sum);
    }
}
