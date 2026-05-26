// Benchmark: Recursion (fibonacci n=30)
public class bench_fibonacci {
    static long fibonacci(int n) {
        if (n <= 1) return n;
        return fibonacci(n - 1) + fibonacci(n - 2);
    }

    public static void main(String[] args) {
        System.out.println(fibonacci(30));
    }
}
