package xyz.waozi.sleep
import kotlin.math.roundToLong

data class Size(val width: Int)
fun main() {
    var visits = 0
    println((0 until 5).first { visits++; it == 2 })
    println(visits)
    val sizes = listOf(Size(640), Size(1200), Size(1360))
    println(sizes.minBy { kotlin.math.abs(it.width - 1280) }.width)
    println(listOf(42).minBy { visits++; it })
    println(visits)
    println(sizes.firstOrNull { it.width == 300 })
    val missing = emptyList<Int>()
    println(missing.minByOrNull { it })
    try { missing.first() } catch (e: NoSuchElementException) { println("empty") }
    try { sizes.first { it.width < 0 } } catch (e: NoSuchElementException) { println("no match") }
    val totals = listOf(1, 2, 3, 4).groupingBy { Size(it % 2) }.fold(10L) { sum, value -> sum + value }
    println(totals[Size(1)])
    println(totals[Size(0)])
    println(totals.size)
    println("\u001C ".ifBlank { visits++; "blank" })
    println("data".ifBlank { visits++; "blank" })
    println(visits)
    val days = listOf(true, true, false, true)
    val streaks = days.runningFold(0) { run, hit -> if (hit) run + 1 else 0 }
    println(streaks.joinToString())
    println(streaks.max())
    println(listOf(-4, -1, -2).min())
    println(missing.maxOrNull())
    try { missing.min() } catch (e: NoSuchElementException) { println("no min") }
    println(sizes.maxByOrNull { it.width }?.width)
    println(listOf(3, null, 4).filterNotNull().average().roundToLong())
    println(listOf(-4, -3).average().roundToLong())
    try { missing.average().roundToLong() } catch (e: IllegalArgumentException) { println("NaN") }
    val source = mutableListOf(1, 2)
    val reverse = source.asReversed()
    source.add(3)
    for (value in reverse) println(value)
    source.add(4)
    println(reverse.size)
    println(reverse.first())
    println(sizes.indexOfFirst { it.width == 1200 })
    println(sizes.indexOfFirst { it.width == 1201 })
    println(sizes.minOf { it.width })
    println(sizes.maxOf { it.width })
    println(missing.minOfOrNull { it })
    sizes.forEachIndexed { index, size -> if (index == 1) return@forEachIndexed; println(index + size.width) }
    for (target in listOf(400, 640, 950, 1200, 1360, 1400)) println(sizes.binarySearchBy(target) { it.width })
    println(sizes.binarySearchBy(640, 1, 3) { it.width })
    val ties = listOf(13, 21, 11, 23)
    println(ties.sortedWith(compareBy<Int> { it / 10 }.thenByDescending { it }).joinToString())
    println(ties.sortedWith(compareBy({ it % 10 }, { it })).joinToString())
    println(ties.sortedWith(compareByDescending<Int> { it % 10 }.thenBy { it }).joinToString())
    println(ties.joinToString())
    val snapshot = source.toList()
    source.add(5)
    println(snapshot.joinToString())
    println("★☀♥♫".toList().joinToString(""))
    println(sequenceOf(1, 4).toList().joinToString())
}
