// Benchmark: Function - closure capture and invocation
import java.util.function.IntUnaryOperator;

public class closure_capture {
    static IntUnaryOperator makeAdder(int n) {
        return x -> x + n;
    }

    public static void main(String[] args) {
        IntUnaryOperator add5 = makeAdder(5);
        IntUnaryOperator add10 = makeAdder(10);
        IntUnaryOperator add20 = makeAdder(20);
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += add5.applyAsInt(i) + add10.applyAsInt(i) + add20.applyAsInt(i);
        }
        System.out.println(sum);
    }
}
