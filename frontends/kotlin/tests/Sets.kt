fun hasGap(index: Int, gaps: Set<Int> = emptySet()) = index in gaps
fun main() {
    val ids = setOf(3, 2, 3, 1, 2)
    println(ids.joinToString("|"))
    println(hasGap(2, ids))
    println(hasGap(2))
    println(emptySet<String>().size)
    println("b, a b,c".split(Regex("[, ]+")).toSet().joinToString("-"))
}
