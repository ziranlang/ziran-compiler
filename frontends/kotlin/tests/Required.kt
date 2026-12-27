private fun identity(value: String?): String = requireNotNull(value)
fun main() {
    var calls = 0
    println(requireNotNull(0) { calls++; "not evaluated" })
    println(checkNotNull(false) { calls++; "not evaluated" })
    println(identity("Sleep log"))
    try { identity(null) } catch (e: IllegalArgumentException) { println(e.message) }
    try { requireNotNull(null) { calls++; "Missing entry" } } catch (e: IllegalArgumentException) { println(e.message) }
    try { checkNotNull(null, { calls++; "Missing state" }) } catch (e: IllegalStateException) { println(e.message) }
    println(calls)
}
