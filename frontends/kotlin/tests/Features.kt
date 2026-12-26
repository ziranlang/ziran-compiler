enum class Phase { Light, Deep }
object Clock { val hour = 7 }
typealias Hour = Int
val morning: Int get() = Clock.hour + 1
fun Int.twice(): Int = this * 2
fun <T> identity(x: T): T = x
fun main() {
    val h: Hour = identity<Int>(morning)
    val add: (Int) -> Int = { x -> x + 1 }
    val result = when (h) {
        7 -> 0
        in 8..10 -> add(h.twice())
        else -> -1
    }
    println("""${Phase.Deep.ordinal} $result""")
    val s: String? = null
    println(s?.length ?: 7)
    var count = 0
    outer@ while (true) {
        count++
        if (count == 3) break@outer
    }
    println(count)
}
