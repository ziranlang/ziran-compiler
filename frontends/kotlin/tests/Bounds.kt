fun light(percent: Int) = (percent.coerceIn(1, 100) * 254 + 50) / 100
fun ticks(ms: Long) = (ms / 100).coerceIn(0, 65534).toInt()
fun gain(ms: Long, seconds: Int) = (ms / (1000f * seconds)).coerceIn(0f, 1f)
class Reading(val stamp: Long) {
    fun fresh(at: Long) = at - stamp < 30000L
    fun label(at: Long) = if (fresh(at)) "current" else "expired"
}
class Interval(val start: Long, val end: Long) {
    fun minutes(until: Long) =
        ((end.takeIf { it > 0 } ?: until) - start).coerceAtLeast(0) / 60000
}
fun main() {
    println(Interval(500, 120499).minutes(600000))
    println(Interval(500, 0).minutes(120500))
    println(Interval(500, 0).minutes(100))
    var reads = 0
    fun bound(): Int { reads++; return 5 }
    println(8.coerceAtMost(bound()) / 2)
    println(4.coerceAtLeast(bound()) / 2)
    println(reads)
    println(2.5.coerceAtLeast(0.5) / 2)
    println(1.5.coerceAtMost(0.5) / 2)
    println("${light(2)} ${light(99)} ${ticks(-1)} ${ticks(7000000)}")
    println(gain(500, 2) / 2)
    println((7.toLong() * 2).coerceIn(0L, 9L) / 2)
    println(4294967295L.toInt())
    println((-7.9).toInt())
    println(3000000000.0.toInt())
    try {
        println(5.coerceIn(9, 1))
    } catch (error: IllegalArgumentException) {
        println("empty")
    }
    val text = "NFC::tag::key"
    println(text.substringBefore("::"))
    println(text.substringAfter("::"))
    println(text.substringBefore(':'))
    println(text.substringAfter('?', "missing"))
    println(text.substringBefore('?'))
    println(Reading(1).label(30001))
}
