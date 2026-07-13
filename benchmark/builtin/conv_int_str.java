// Benchmark: Builtin - int<->str conversion
public class conv_int_str {
    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            String s = Integer.toString(i);
            sum += s.length();
        }
        System.out.println(sum);
    }
}
