// Benchmark: OOP - class instantiation
public class class_instantiate {
    static class Point {
        int x;
        int y;
        void init(int x, int y) {
            this.x = x;
            this.y = y;
        }
        int getX() { return x; }
        int getY() { return y; }
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            Point p = new Point();
            p.init(i, i + 1);
            sum += p.getX() + p.getY();
        }
        System.out.println(sum);
    }
}
