// Benchmark: Micro - len() call hot loop
import java.util.Arrays;
import java.util.List;

public class len_call {
    public static void main(String[] args) {
        List<Integer> arr = Arrays.asList(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
        String s = "hello world";
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += arr.size() + s.length();
        }
        System.out.println(sum);
    }
}
