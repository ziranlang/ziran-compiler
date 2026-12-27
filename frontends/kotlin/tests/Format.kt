package xyz.waozi.sleep

fun main() {
    val unit = "ms"
    val ratings = listOf(4, 4, 4, 5)
    println("Rating %.1f / 5 · %d rated".format(ratings.average(), ratings.size))
    println("Stop · %d:%02d".format(1234, 3))
    println("%.1f $unit · average of %d nightly values".format(-1.25, 7))
    println("%04d · %02d · %.2f%%".format(-5, 120, 1.235))
    println("%.1f".format(4.0))
    println("${"%02d".format(4)} minutes")
    println("%.1f · %.0f · %5d".format(-0.0, 2.5, -3))
    println("%d%%%n%f".format(80, 3.5))
    var count = 0
    fun next(): Int { count++; return count }
    println("%d/%d".format(next(), next()))
}
