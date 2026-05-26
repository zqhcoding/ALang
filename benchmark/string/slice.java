public class slice {
    public static void main(String[] args) {
        String s = "abcdefghij".repeat(1000);
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i += 2) {
            sb.append(s.charAt(i));
        }
        System.out.println(sb.length());
    }
}
