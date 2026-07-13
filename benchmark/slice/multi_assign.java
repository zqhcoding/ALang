// Benchmark: Slice - multi-return value destructuring
import java.util.Arrays;
import java.util.List;

public class multi_assign {
    static List<Integer> pairReturn(int a, int b) {
        return Arrays.asList(a, b);
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            List<Integer> p = pairReturn(i, i + 1);
            sum += p.get(0) + p.get(1);
        }
        System.out.println(sum);
    }
}
