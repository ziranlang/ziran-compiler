class Math {}

public class Main {
    static int calls;

    static double next() {
        calls++;
        return 1e100;
    }

    static int twice(int value) {
        return value * 2;
    }

    public static void main(String[] args) {
        int saturated = (int) next();
        float rounded = 16777217f;
        double zero = 0.0;
        int largest = 2147483647;
        System.out.println(twice(21));
        System.out.println(saturated);
        System.out.println(calls);
        System.out.println(rounded == 16777216f);
        System.out.println((int) (zero / zero));
        System.out.println(largest * 2);
    }
}
