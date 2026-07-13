// Benchmark: OOP - multiple inheritance MRO call
// Java doesn't support multiple class inheritance, use interfaces
public class mro_call {
    interface IA {
        int common();
        int onlyA();
    }
    interface IB {
        int common();
        int onlyB();
    }
    static class A implements IA {
        public int common() { return 1; }
        public int onlyA() { return 10; }
    }
    static class B implements IB {
        public int common() { return 2; }
        public int onlyB() { return 20; }
    }
    static class C extends A implements IB {
        B b = new B();
        public int common() { return super.common(); }
        public int onlyB() { return b.onlyB(); }
        int ownMethod() { return 100; }
    }

    public static void main(String[] args) {
        C c = new C();
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += c.common() + c.onlyA() + c.onlyB() + c.ownMethod();
        }
        System.out.println(sum);
    }
}
