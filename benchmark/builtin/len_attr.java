// Benchmark: Builtin - len attribute on various types
import java.util.Arrays;
import java.util.List;

public class len_attr {
    public static void main(String[] args) {
        List<Integer> arr = Arrays.asList(1, 2, 3, 4, 5);
        String s = "hello world";
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += arr.size();
            sum += s.length();
        }
        System.out.println(sum);
    }
}
