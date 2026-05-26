public class find {
    public static void main(String[] args) {
        String s = "a".repeat(10000) + "xyz";
        System.out.println(s.indexOf("xyz"));
    }
}
