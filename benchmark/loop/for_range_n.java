// Benchmark: Loop - for-range N
public class for_range_n {
    public static void main(String[] args) {
        int n = 10000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += i;
        }
        System.out.println(sum);
    }
}
