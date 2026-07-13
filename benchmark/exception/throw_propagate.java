// Benchmark: Exception - throw propagation through call stack
public class throw_propagate {
    static int level3(int n) throws Exception {
        if (n < 0) {
            throw new Exception("negative");
        }
        return n;
    }
    static int level2(int n) throws Exception {
        return level3(n) * 2;
    }
    static int level1(int n) throws Exception {
        return level2(n) + 1;
    }

    public static void main(String[] args) {
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            try {
                sum += level1(i);
                sum += level1(-1);
            } catch (Exception e) {
                sum += 1;
            }
        }
        System.out.println(sum);
    }
}
