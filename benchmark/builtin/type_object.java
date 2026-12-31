// Benchmark: Builtin - type() on a user-class instance plus name compare
public class type_object {
    static class Cell {
    }

    public static void main(String[] args) {
        int n = 1000000;
        Cell obj = new Cell();
        long hits = 0;
        for (int i = 0; i < n; i++) {
            String t = obj.getClass().getSimpleName();
            if (t.equals("Cell")) {
                hits += 1;
            }
        }
        System.out.println(hits);
    }
}
