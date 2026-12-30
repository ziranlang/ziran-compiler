// Classes, integers of all sizes, floating types, arrays and exceptions.
abstract class Shape {
  abstract double area();

  String label() {
    return "shape " + area();
  }
}

class Circle extends Shape {
  final double radius;

  Circle(double radius) {
    this.radius = radius;
  }

  double area() {
    return Math.PI * radius * radius;
  }
}

class Box extends Shape {
  final int width;
  final int height;

  Box(int width, int height) {
    this.width = width;
    this.height = height;
  }

  double area() {
    return width * height;
  }
}

public class Shapes {
  static int hash(String text) {
    int h = 0;
    for (int i = 0; i < text.length(); i++) {
      h = h * 31 + text.charAt(i);
    }
    return h;
  }

  static long mix(long x) {
    x ^= x >>> 33;
    x *= 0x1b873593cc9e2dL;
    x ^= x >> 29;
    return x;
  }

  static int fail(int[] cells, int how) {
    Shape[] none = new Shape[1];
    if (how == 0) {
      return 1 / (cells.length - 16);
    }
    if (how == 1) {
      return cells[cells.length];
    }
    return (int) none[0].area();
  }

  public static void main(String[] args) {
    Shape[] shapes = new Shape[10];
    for (int i = 0; i < 5; i++) {
      shapes[2 * i] = new Circle(i / 2.0);
      shapes[2 * i + 1] = new Box(i, i + 1);
    }
    double total = 0;
    for (Shape shape : shapes) {
      total += shape.area();
    }
    System.out.println(total + " " + shapes[2].label() + " " + shapes[3].label());
    long mixed = 1;
    int packed = Integer.MAX_VALUE;
    byte small = 0;
    char letter = 'a';
    for (int i = 0; i < 1000; i++) {
      mixed = mix(mixed + i);
      packed += i;
      small += 7;
      letter += 1;
    }
    System.out.println(mixed + " " + packed + " " + small + " " + (int) letter + " " + hash("machine code"));
    int[] cells = new int[16];
    for (int i = 0; i < 64; i++) {
      cells[i & 15] ^= i * 0x9e3779b9 >>> 5;
    }
    long sum = 0;
    for (int cell : cells) {
      sum = sum * 3 + cell;
    }
    int least = Integer.MIN_VALUE;
    int minus = (int) -total / 100;
    System.out.println(sum + " " + minus + " " + -7 / 2 + " " + -7 % 3 + " " + (least >> 3) + " " + (mixed % 1000));
    for (int how = 0; how < 3; how++) {
      try {
        System.out.println(fail(cells, how));
      } catch (RuntimeException error) {
        System.out.println("failed " + how);
      }
    }
    throw new IllegalStateException("the end");
  }
}
