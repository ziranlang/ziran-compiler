package xyz.waozi.sleep

enum class Channel {
    ALARM, LIGHT;
    fun label() = when (this) {
        ALARM -> "ring"
        LIGHT -> "glow"
    }
}

data class Interval(val start: Int, val end: Int)
private val Interval.stageKey get() = "$start-$end"

private var calls = 0

object Registry {
    val count: Int
    init {
        calls++
        count = current()
    }
    private fun current() = calls
}

fun <T> keep(value: T): T = value

fun main() {
    println(calls)
    println(Registry.count)
    println(Registry.count)
    println(calls)
    val nested = keep<List<List<Int>>>(listOf(listOf(7)))
    println(nested[0][0])
    val label = "outer"
    println(when (val label = nested[0][0]) {
        in 5..<7 -> "low"
        in 7..9 -> "inside $label"
        else -> "high"
    })
    println(label)
    println(Channel.ALARM.label())
    println(Channel.LIGHT.label())
    println(Interval(4, 9).stageKey)
    for (value in listOf(null, 4, null, 5)) {
        val item = value ?: continue
        println(item)
    }
    val rows = List(4) {
        if (it == 1) return@List 8
        it
    }
    println(rows.joinToString())
    println("١९９".map(Char::digitToInt).joinToString(""))
    val missing: String? = null
    try { println(missing!!) } catch (e: NullPointerException) { println("missing") }
}
