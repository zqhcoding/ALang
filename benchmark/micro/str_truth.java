// Benchmark: Micro - string truthiness in conditionals
public class str_truth {
    public static void main(String[] args) {
        int n = 1000000;
        String s = "hello world this is a non-empty test string";
        long count = 0;
        for (int i = 0; i < n; i++) {
            if (!s.isEmpty()) {
                count++;
            }
        }
        System.out.println(count);
    }
}
