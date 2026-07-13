// Benchmark: Micro - string subscript (char access) hot loop
public class str_subscript {
    public static void main(String[] args) {
        String s = "abcdefghij";
        int n = 1000000;
        long sum = 0;
        int slen = s.length();
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i % slen);
            if (c == 'a') {
                sum += 1;
            } else {
                sum += 2;
            }
        }
        System.out.println(sum);
    }
}
