// Benchmark: Micro - string equality compare hot loop (local vs constant)
public class str_equal {
    public static void main(String[] args) {
        int n = 1000000;
        String s = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
        String tag = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789ab";
        long hits = 0;
        for (int i = 0; i < n; i++) {
            if (s.equals(tag)) {
                hits += 1;
            }
        }
        System.out.println(hits);
    }
}
