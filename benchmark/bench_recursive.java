// Benchmark: Comprehensive Recursion
public class bench_recursive {
    static int hanoiMoves(int n) {
        if (n == 1) return 1;
        return hanoiMoves(n - 1) + 1 + hanoiMoves(n - 1);
    }

    static int collatzSteps(int n) {
        if (n == 1) return 0;
        if (n % 2 == 0) return 1 + collatzSteps(n / 2);
        return 1 + collatzSteps(3 * n + 1);
    }

    static int sumCollatz(int limit) {
        int total = 0;
        for (int i = 1; i <= limit; i++) {
            total += collatzSteps(i);
        }
        return total;
    }

    static int gcd(int a, int b) {
        if (b == 0) return a;
        return gcd(b, a % b);
    }

    static int sumGcd(int limit) {
        int total = 0;
        for (int i = 1; i <= limit; i++) {
            total += gcd(i * 181 + 7, i * 257 + 11);
        }
        return total;
    }

    static long treeSum(int depth, int val) {
        if (depth == 0) return val;
        return treeSum(depth - 1, val * 2 + 1) + treeSum(depth - 1, val * 3 + 2);
    }

    public static void main(String[] args) {
        System.out.print(hanoiMoves(21));
        System.out.print(sumCollatz(200));
        System.out.print(sumGcd(1000));
        System.out.println(treeSum(12, 1));
    }
}
