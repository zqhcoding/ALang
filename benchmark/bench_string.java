// Benchmark: String concatenation in loop
public class bench_string {
    public static void main(String[] args) {
        int n = 10000;
        StringBuilder sb = new StringBuilder(n);
        for (int i = 0; i < n; i++) {
            sb.append('a');
        }
        System.out.println(sb.length());
    }
}
