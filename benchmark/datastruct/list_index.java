// Benchmark: Data structure - list index access
import java.util.ArrayList;

public class list_index {
    public static void main(String[] args) {
        ArrayList<Integer> arr = new ArrayList<>();
        for (int i = 0; i < 1000; i++) {
            arr.add(i);
        }
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < 1000; j++) {
                sum += arr.get(j);
            }
        }
        System.out.println(sum);
    }
}
