// Benchmark: Loop - simple while loop with arithmetic
public class while_simple {
    public static void main(String[] args) {
        int n = 2000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += i * 2 - 1;
        }
        System.out.println(sum);
    }
}
