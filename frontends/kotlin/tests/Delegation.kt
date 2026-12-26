interface Scale { fun apply(x: Int): Int }
class Factor(val n: Int) : Scale {
    override fun apply(x: Int): Int = n * x
}
class Proxy(val delegate: Scale) : Scale by delegate
class Level(var n: Int) {
    init { n += 2 }
    constructor() : this(3)
    var score: Int = 0
        set(x) { field = x * 2 }
}
data class Pairing(val left: Int, val right: Int)
inline fun <reified T> matches(value: Any): Boolean = value is T
fun main() {
    val level = Level()
    val (left, right) = Pairing(2, 4)
    level.score = Proxy(Factor(left)).apply(right)
    var count = 0
    val cached by lazy { ++count }
    println(level.score + level.n + cached + cached + count)
    try {
        throw IllegalArgumentException("value")
    } catch (e: IllegalStateException) {
        println("wrong catch")
    } catch (e: IllegalArgumentException) {
        println(e.message)
    } finally {
        println(matches<String>(level.n))
    }
}
