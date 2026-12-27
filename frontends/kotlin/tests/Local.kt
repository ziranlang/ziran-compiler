fun halves(base: Int): List<Int> {
    fun next(i: Int) = base + i
    fun half(i: Int): Int { return next(i) / 2 }
    return List(4) { half(it) }
}
fun main() {
    var count = 0
    fun size(): Int { count++; return 3 }
    fun item(i: Int): String { count++; return "item$i" }
    println(halves(3).joinToString("/"))
    println(List(size()) { index -> item(index) }.joinToString("|"))
    println(List(0) { item(it) }.size)
    try {
        println(List(-1) { item(it) }.size)
    } catch (e: IllegalArgumentException) {
        println("negative")
    }
    println(count)
}
