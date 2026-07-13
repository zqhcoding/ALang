// Benchmark: String - trim and count hot loop
public class trim_count {
    public static void main(String[] args) {
        String s = "   hello world hello world hello   ";
        int n = 1000000;
        long sum = 0;
        String t = s.trim();
        for (int i = 0; i < n; i++) {
            sum += t.length();
            int count = 0;
            int idx = 0;
            while ((idx = s.indexOf("hello", idx)) >= 0) {
                count++;
                idx += 5;
            }
            sum += count;
        }
        System.out.println(sum);
    }
}
