// Benchmark: Data structure - dict get/set
import java.util.HashMap;

public class dict_get_set {
    public static void main(String[] args) {
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            HashMap<Integer, Integer> d = new HashMap<>();
            for (int j = 0; j < 100; j++) {
                d.put(j, j * 2);
            }
            for (int j = 0; j < 100; j++) {
                sum += d.get(j);
            }
        }
        System.out.println(sum);
    }
}
