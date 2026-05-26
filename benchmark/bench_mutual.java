// Benchmark: Mutual Recursion (cross-function calls)
public class bench_mutual {
    static int mutual2F(int k, int n) {
        if (n <= 0) return 0;
        return mutual2F((k + 1) % 2, n - 1) + 1;
    }

    static int mutual3F(int k, int n) {
        if (n <= 0) return 0;
        return mutual3F((k + 1) % 3, n - 1) + 1;
    }

    static int mutual4F(int k, int n) {
        if (n <= 0) return 0;
        return mutual4F((k + 1) % 4, n - 1) + 1;
    }

    static int mutual5F(int k, int n) {
        if (n <= 0) return 0;
        return mutual5F((k + 1) % 5, n - 1) + 1;
    }

    static int mutual10F(int k, int n) {
        if (n <= 0) return 0;
        return mutual10F((k + 1) % 10, n - 1) + 1;
    }

    public static void main(String[] args) {
        int r2 = 0;
        for (int i = 0; i < 5000; i++) {
            r2 += mutual2F(0, 20);
        }
        int r3 = 0;
        for (int i = 0; i < 3333; i++) {
            r3 += mutual3F(0, 20);
        }
        int r4 = 0;
        for (int i = 0; i < 2500; i++) {
            r4 += mutual4F(0, 20);
        }
        int r5 = 0;
        for (int i = 0; i < 2000; i++) {
            r5 += mutual5F(0, 20);
        }
        int r10 = 0;
        for (int i = 0; i < 1000; i++) {
            r10 += mutual10F(0, 20);
        }
        System.out.print(r2);
        System.out.print(r3);
        System.out.print(r4);
        System.out.print(r5);
        System.out.println(r10);
    }
}
