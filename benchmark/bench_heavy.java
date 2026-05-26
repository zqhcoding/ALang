// Benchmark: Heavy computation (nested loops + arithmetic)
public class bench_heavy {
    public static void main(String[] args) {
        int n = 500;
        double result = 0.0;
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < n; j++) {
                result += (i * j) / (i + j + 1.0);
            }
        }
        java.io.PrintStream ps = System.out;
        ps.printf("%.15f%n", new Object[]{Double.valueOf(result)});
    }
}
