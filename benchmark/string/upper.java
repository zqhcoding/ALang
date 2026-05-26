public class upper {
    public static void main(String[] args) {
        String s = "a".repeat(10000);
        String result = s.toUpperCase();
        System.out.println(result.length());
    }
}
