// Benchmark: Data structure - set membership test
import java.util.HashSet;
import java.util.Set;

public class set_member {
    public static void main(String[] args) {
        Set<Integer> s = new HashSet<>();
        for (int i = 0; i < 1000; i++) {
            s.add(i);
        }
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < 1000; j++) {
                if (s.contains(j)) {
                    sum++;
                }
            }
        }
        System.out.println(sum);
    }
}
