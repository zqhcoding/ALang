// Benchmark: Data structure - list append and pop
import java.util.ArrayList;

public class list_append_pop {
    public static void main(String[] args) {
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            ArrayList<Integer> arr = new ArrayList<>();
            for (int j = 0; j < 100; j++) {
                arr.add(j);
            }
            while (!arr.isEmpty()) {
                sum += arr.remove(arr.size() - 1);
            }
        }
        System.out.println(sum);
    }
}
