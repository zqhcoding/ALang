// Benchmark: Format - string interpolation
public class fstr_interpolate {
    public static void main(String[] args) {
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            String s = String.format("val=%d, dbl=%d, half=%d", i, i * 2, i / 2);
            sum += s.length();
        }
        System.out.println(sum);
    }
}
