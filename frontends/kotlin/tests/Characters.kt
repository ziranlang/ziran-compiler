package xyz.waozi.sleep

fun main() {
    val text = "aé九١²Ⅷ𐐀\u0301"
    println(text.count())
    println(text.count(Char::isLetterOrDigit))
    println("".count(Char::isLetterOrDigit))
    println(listOf(1, 2, 3).count { it > 1 })
    var calls = 0
    fun values(): String { calls++; return "a!9" }
    println("${values().count(Char::isLetterOrDigit)} $calls")
}
