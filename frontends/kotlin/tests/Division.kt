fun duration(minutes: Long) = "${minutes / 60}h ${minutes % 60}m"
fun quotient(n: Int, d: Int) = n / d
fun ratio(n: Double, d: Int) = n / d
class Night(val start: Long, val end: Long) {
    fun minutes() = (end - start) / 60000
}
fun main() {
    println(duration(125))
    println(duration(59))
    val night = Night(1000, 126000)
    println(night.minutes())
    println("${quotient(-7, 2)} ${quotient(7, -2)} ${quotient(-7, -2)} ${quotient(-1, 2)}")
    val elapsed = (125000L - 5000L) / 1000
    println(elapsed / 7 / 2)
    var x = -7
    x /= 2
    println(x)
    println(quotient(15, 2) / 2)
    println(quotient(-2147483648, -1))
    println(5000000001L / 2)
    val half = 7f / 2
    println("$half ${ratio(-7.0, 2)} ${7 / 2.0} ${7.toDouble() / 2}")
    try {
        println(quotient(7, 0))
    } catch (error: ArithmeticException) {
        println("zero")
    }
}
