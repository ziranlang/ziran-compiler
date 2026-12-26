package demo
import kotlin.math.abs

data class Point(val x: Int, val y: Int) {
    fun norm(): Int = abs(x) + abs(y)
}
fun twice(x: Int): Int = x * 2
fun main() {
    val p = Point(-3, 4)
    val values = listOf(1, 2, 3, 4)
    val squares = values.filter { it > 1 }.map { n -> n * n }
    var total = 0
    for (i in 1..3) total += twice(i)
    while (total < 14) total++
    val label = if (p.norm() == 7) "yes" else "no"
    println("$label $total ${squares.sum()}")
    println(squares.joinToString("|"))
}
