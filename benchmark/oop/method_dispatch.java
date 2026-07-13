// Benchmark: OOP - method dispatch hot loop
public class method_dispatch {
    static class Counter {
        int count = 0;
        int inc() { return ++count; }
        int dec() { return --count; }
        int get() { return count; }
        int reset() { count = 0; return count; }
    }

    public static void main(String[] args) {
        Counter c = new Counter();
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += c.inc();
            sum += c.dec();
            sum += c.get();
        }
        System.out.println(sum);
    }
}
