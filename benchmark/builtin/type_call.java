// Benchmark: Builtin - type() call in hot loop
public class type_call {
    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            String t1 = Integer.class.getSimpleName();
            String t2 = String.class.getSimpleName();
            String t3 = Double.class.getSimpleName();
            if (t1.equals(t2)) {
                sum += 1;
            } else {
                sum += 2;
            }
        }
        System.out.println(sum);
    }
}
