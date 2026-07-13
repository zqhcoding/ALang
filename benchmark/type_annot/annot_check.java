// Benchmark: Type annotation - annotation check overhead
public class annot_check {
    static int add(int a, int b) {
        return a + b;
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += add(i, i + 1);
        }
        System.out.println(sum);
    }
}
