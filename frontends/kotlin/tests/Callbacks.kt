package xyz.waozi.sleep

data class Entry(val rank: Int, val label: String)
fun emit(value: String?) {
    val message = value ?: return
    if (message.isEmpty()) return
    println(message)
}
fun count(value: Int?): Int {
    val number = value ?: return -1
    return number + 1
}
fun transform(a: Int = 1, b: Int = 2, op: (Int) -> Int = { it }): Int = op(a + b)
fun main() {
    check("GWR".map { if (it == 'G') "green" else "other" }.joinToString() == "green, other, other")
    check(transform() == 3)
    check(transform(4) { it * 2 } == 12)
    check(transform(b = 5) { it + 1 } == 7)
    println(listOf(listOf(1, 2), emptyList<Int>()))
    check(listOf("a", null).toString() == "[a, null]")
    emit(null)
    emit("")
    emit("ready")
    println("${count(null)} ${count(0)}")
    var reads = 0
    fun entries(): List<Entry> {
        reads++
        return listOf(Entry(3, "D"), Entry(1, "B"), Entry(1, "C"), Entry(0, "A"))
    }
    val original = entries()
    val ordered = original.sortedBy { it.rank }.map { it.rank to it.label }
    val labels = ordered.mapIndexed { index, (rank, label) ->
        val item = "$index/$rank"
        "$item/$label"
    }
    println(labels.joinToString("|"))
    println(original.map { (_, label) -> label }.joinToString(""))
    println(entries().mapIndexed { i, _ -> i }.joinToString())
    println(reads)
    println(listOf("b", "a", "a").sortedBy { it }.joinToString())
    println(listOf(1, 2).map { x -> listOf(10, 20).mapIndexed { i, y -> x + i + y }.joinToString() }.joinToString("/"))
}
