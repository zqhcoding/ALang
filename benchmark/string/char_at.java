// Benchmark: String - char access via subscript
public class char_at {
    public static void main(String[] args) {
        String s = "abcdefghijklmnopqrstuvwxyz";
        int n = 1000000;
        long sum = 0;
        int slen = s.length();
        for (int i = 0; i < n; i++) {
            for (int j = 0; j < slen; j++) {
                char c = s.charAt(j);
                if (c == 'a') {
                    sum += 1;
                } else {
                    sum += 2;
                }
            }
        }
        System.out.println(sum);
    }
}
