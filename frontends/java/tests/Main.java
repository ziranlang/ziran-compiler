import sample.Array;
import sample.Map;

class Math {}

class Cell<T> {
    T value;

    Cell(T value) {
        this.value = value;
    }
}

public class Main {
    static int calls;

    static double next() {
        calls++;
        return 1e100;
    }

    static int twice(int value) {
        return value * 2;
    }

    static int sum(Map map, Array array) {
        return map.points() + array.points();
    }

    public static void main(String[] args) {
        // Class literals use generic maps in the generated descriptor helpers.
        System.out.println(String.class.getName());
        Map map = new Map();
        Array array = new Array();
        Object object = array;
        System.out.println(Array.class.getName());
        System.out.println(Map.class.getName());
        System.out.println(Array[].class.getName());
        System.out.println(object instanceof Array);
        System.out.println(object instanceof Map);
        System.out.println(Array.class.isInstance(object));
        System.out.println(Map.class.isInstance(map));
        System.out.println(sum(map, array) + Map.initial());
        Cell<Cell<String>> left = new Cell<Cell<String>>(new Cell<String>("left"));
        var right = new Cell<Cell<String>>(new Cell<String>("right"));
        var deep = new Cell<Cell<Cell<String>>>(left);
        System.out.println(deep.value.value.value);
        System.out.println(right.value.value);
        System.out.println(32 >> 2);
        System.out.println(32 >>> 1);
        int Map = 4;
        System.out.println(Map);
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
        try {
            throw new IllegalArgumentException("range");
        } catch (IllegalArgumentException error) {
            System.out.println(error.getMessage());
        }
        try {
            try {
                throw new IllegalStateException("IllegalArgumentException");
            } catch (IllegalArgumentException error) {
                System.out.println("wrong handler");
            }
        } catch (Exception error) {
            System.out.println(error.getMessage());
        }
    }
}
