// Benchmark: Slice - array copy via slicing
import java.util.ArrayList;
import java.util.List;

public class slice_copy {
    public static void main(String[] args) {
        List<Integer> arr = new ArrayList<>();
        for (int i = 1; i <= 20; i++) {
            arr.add(i);
        }
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            List<Integer> s = new ArrayList<>(arr.subList(0, 10));
            sum += s.size();
        }
        System.out.println(sum);
    }
}
