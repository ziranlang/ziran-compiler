class Sample(val bpm: Int, val rr: List<Int>) {
    fun row() = "$bpm,${rr.size},${rr.joinToString(",")}"
    fun local(bpm: Int) = "$bpm"
}
fun main() {
    val sample = Sample(61, listOf(992, 1000))
    println(sample.row())
    println(sample.local(75))
    println("${"}" /* } */} done")
    println("""raw ${listOf(1, 2).joinToString("|")}""")
    println("nested ${"value ${1 + 2}"}")
    println("\$literal")
}
