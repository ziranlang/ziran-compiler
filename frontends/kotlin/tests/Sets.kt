fun hasGap(index: Int, gaps: Set<Int> = emptySet()) = index in gaps
data class Item(val n: Int)
fun main() {
    require(sequenceOf(1, 2).mapNotNull { Item(it) }.toList() == listOf(Item(1), Item(2)))
    require(listOf(2, 1) != listOf(1, 2))
    require(arrayOf(1) != arrayOf(1))
    val ids = setOf(3, 2, 3, 1, 2)
    println(ids.joinToString("|"))
    println(hasGap(2, ids))
    println(hasGap(2))
    println(emptySet<String>().size)
    println("b, a b,c".split(Regex("[, ]+")).toSet().joinToString("-"))
}
