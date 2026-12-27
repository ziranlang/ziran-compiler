package xyz.waozi.sleep

class Accumulator {
    var total = 0
    fun add(value: Int) { total += value }
}

fun visit(rows: Sequence<String>, index: Int, accept: (String, Int, Boolean) -> Unit) {
    for (row in rows) {
        val fields = row.split(',')
        val value = fields.getOrNull(index)?.toIntOrNull()
        if (value == null) continue
        accept(row, value, true)
    }
}

fun main() {
    val accumulator = Accumulator()
    val values = mutableListOf<Int>()
    var count = 0
    visit(sequenceOf("a,12", "b", "c,", "d,-7", "e,+003"), 1) { _, value, _ ->
        accumulator.add(value)
        values.add(value)
        count++
    }
    println("$count ${accumulator.total} ${values.size}")
    println(listOf("1").getOrNull(-1))
    for (text in listOf("", "-", "+", " 7", "7 ", "1.0", "1e2", "0x10", "1_0", "-0", "٢７",
                        "2147483647", "-2147483648", "2147483648", "-2147483649")) {
        println(text.toIntOrNull())
    }
    for (text in listOf("9223372036854775807", "9223372036854775808", "-9223372036854775808",
                        "-9223372036854775809", "+000000000000000000000000000017")) {
        println(text.toLongOrNull() != null)
    }
}
