public class split {
    public static void main(String[] args) {
        String s = "a,".repeat(5000) + "a";
        String[] parts = s.split(",");
        System.out.println(parts.length);
    }
}
