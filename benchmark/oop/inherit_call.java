// Benchmark: OOP - inheritance method call
public class inherit_call {
    static class Base {
        int foo() { return 1; }
        int bar() { return 2; }
        int baz() { return 3; }
    }
    static class Derived extends Base {
        int foo() { return 10; }
    }

    public static void main(String[] args) {
        Derived d = new Derived();
        int n = 1000000;
        long sum = 0;
        for (int i = 0; i < n; i++) {
            sum += d.foo() + d.bar() + d.baz();
        }
        System.out.println(sum);
    }
}
