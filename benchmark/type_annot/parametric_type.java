// Benchmark: Type annotation - parametric type annotation
import java.util.Arrays;
import java.util.List;

public class parametric_type {
    static int processList(List<Integer> items) {
        long sum = 0;
        for (int x : items) {
            sum += x;
        }
        return (int)sum;
    }

    public static void main(String[] args) {
        List<Integer> arr = Arrays.asList(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += processList(arr);
        }
        System.out.println(sum);
    }
}
