// Benchmark: GC - throughput
public class gc_throughput {
    static class Node {
        int val;
        Node next;
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            Node node = new Node();
            node.val = i;
            node.next = null;
            sum += node.val;
        }
        System.out.println(sum);
    }
}
