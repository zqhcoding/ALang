// Benchmark: Function - keyword arguments
public class kw_args {
    static int compute(int a, int b, int c) {
        return a + b * 2 + c * 3;
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += compute(i, i, i);
        }
        System.out.println(sum);
    }
}
