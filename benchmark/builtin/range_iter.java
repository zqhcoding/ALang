// Benchmark: Builtin - range iteration
public class range_iter {
    public static void main(String[] args) {
        int n = 10000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < 100; j++) {
                sum += j;
            }
        }
        System.out.println(sum);
    }
}
