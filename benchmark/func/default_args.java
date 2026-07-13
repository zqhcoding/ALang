// Benchmark: Function - default arguments
public class default_args {
    static int compute(int a, int b, int c) {
        return a + b + c;
    }
    static int compute(int a) {
        return compute(a, 10, 20);
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += compute(i);
        }
        System.out.println(sum);
    }
}
