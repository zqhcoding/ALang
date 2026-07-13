// Benchmark: Exception - try/catch in hot loop
public class try_catch_hot {
    static int riskyCompute(int n) throws Exception {
        if (n % 100 == 0) {
            throw new Exception("divisible by 100");
        }
        return n * 2;
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 1; i < n; i++) {
            try {
                sum += riskyCompute(i);
            } catch (Exception e) {
                sum += 1;
            }
        }
        System.out.println(sum);
    }
}
