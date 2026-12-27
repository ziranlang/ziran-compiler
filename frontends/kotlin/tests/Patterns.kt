private fun pattern(day: Boolean, seconds: Boolean, offset: Boolean) = buildString {
    if (day) append("MMM d, ")
    append("HH:mm")
    if (seconds) append(":ss")
    if (offset) append(" xxx")
}
fun main() {
    println(pattern(false, false, false))
    println(pattern(true, true, true))
    println(buildString(capacity = 5) { append("a").append(length); this.append("b") })
    println(buildString { append("outer"); append(buildString { append(" inner") }); append(length) })
    println("nested ${buildString { append(42) }}")
    println(buildString { append("done"); return@buildString })
}
