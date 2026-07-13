// Benchmark: GC - pause pressure (cyclic garbage simulation)
public class gc_pause {
    static class Node {
        int val;
        Node peer;
    }

    public static void main(String[] args) {
        int n = 100000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            Node a = new Node();
            Node b = new Node();
            a.val = i;
            b.val = i * 2;
            a.peer = b;
            b.peer = a;
            sum += a.val + b.val;
        }
        System.out.println(sum);
    }
}
