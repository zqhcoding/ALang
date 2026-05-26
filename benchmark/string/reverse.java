public class reverse {
    public static void main(String[] args) {
        String s = "abcdefghij".repeat(1000);
        String result = new StringBuilder(s).reverse().toString();
        System.out.println(result.length());
    }
}
