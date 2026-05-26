public class concat {
    public static void main(String[] args) {
        StringBuilder sb = new StringBuilder(10000);
        for (int i = 0; i < 10000; i++) {
            sb.append('a');
        }
        System.out.println(sb.length());
    }
}
