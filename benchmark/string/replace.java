public class replace {
    public static void main(String[] args) {
        String s = "ab".repeat(5000);
        String result = s.replace("a", "aa");
        System.out.println(result.length());
    }
}
