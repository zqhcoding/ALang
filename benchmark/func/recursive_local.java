// Benchmark: Function - local recursion (sum of digits)
public class recursive_local {
    static int sumDigits(int n) {
        if (n == 0) {
            return 0;
        }
        return (n % 10) + sumDigits(n / 10);
    }

    public static void main(String[] args) {
        int n = 1000000;
        long sum = 0;
        for (int i = 1; i < n; i++) {
            sum += sumDigits(i);
        }
        System.out.println(sum);
    }
}
