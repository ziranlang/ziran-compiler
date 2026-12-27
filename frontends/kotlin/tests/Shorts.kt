package xyz.waozi.sleep

fun main() {
    var calls = 0
    fun length(): Int { calls++; return 4 }
    fun sample(i: Int): Short { calls++; return (32766 + i).toShort() }
    val buffer = ShortArray(length()) { sample(it) }
    for (i in buffer.indices) println(buffer[i])
    println(calls)
    println(ShortArray(2).joinToString())
    println(ShortArray(0).indices.count())
    println(Short.MIN_VALUE)
    println(Short.MAX_VALUE)
    try { println(ShortArray(-1).size) } catch (error: NegativeArraySizeException) { println("negative") }
    require(buffer.size == 4)
    try { require(false) } catch (error: IllegalArgumentException) { println(error.message) }
}
