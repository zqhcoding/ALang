// Benchmark: String - startsWith/endsWith hot loop
public class starts_ends {
    public static void main(String[] args) {
        String s = "hello world foo bar baz";
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            if (s.startsWith("hello")) {
                sum += 1;
            }
            if (s.endsWith("baz")) {
                sum += 2;
            }
        }
        System.out.println(sum);
    }
}
