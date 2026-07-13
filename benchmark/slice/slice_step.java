// Benchmark: Slice - string step slicing
public class slice_step {
    public static void main(String[] args) {
        String s = "abcdefghijklmnopqrstuvwxyz";
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            StringBuilder sb = new StringBuilder();
            for (int j = 0; j < s.length(); j += 2) {
                sb.append(s.charAt(j));
            }
            sum += sb.length();
        }
        System.out.println(sum);
    }
}
