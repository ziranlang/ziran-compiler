package xyz.waozi.sleep

fun pairIndex(grid: String, round: Int, count: Int) = Math.floorMod(grid.hashCode() + round, count)
class Pattern(val cells: List<Int>) {
    val unique = cells.distinct()
    val count get() = unique.size
}
fun Pattern.summary(): String {
    val (low, high) = unique.partition { it < 4 }
    val labels = mapOf("low" to low.size, "high" to high.size)
    return "$count " + labels.map { (key, size) -> "$key=$size" }.joinToString()
}
fun main() {
    println(Pattern(listOf(8, 0, 8, 1)).summary())
    for (grid in listOf("", "night:018", "⏰🌙:716", "polygenelubricants")) {
        println("${grid.hashCode()} ${pairIndex(grid, 2, 6)}")
    }
    for (cell in 0..8) if (cell.digitToChar() in "018") println(cell)
    println(35.digitToChar(36))
    println(10.digitToChar(16))
    for (v in listOf(-1, 10)) {
        try { println(v.digitToChar()) } catch (e: IllegalArgumentException) { println("invalid digit") }
    }
    try { println(0.digitToChar(37)) } catch (e: IllegalArgumentException) { println("invalid radix") }
    println(Math.floorMod(-7, 3))
    println(Math.floorMod(7, -3))
    println(Math.floorMod(-6, -3))
    try { println(Math.floorMod(7, 0)) } catch (e: ArithmeticException) { println("zero") }
}
