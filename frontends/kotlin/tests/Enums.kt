enum class Topic(val title: String, private val terms: String) {
    FIRST("Phone", "battery"),
    SECOND("Wearable", "pulse"),
    ;
    fun matches(query: String) = query.trim().split(' ').all { "$title $terms".contains(it, ignoreCase = true) }
    fun describe() = "$ordinal $name $title"
}
fun main() {
    val t = Topic.SECOND
    println(t.describe())
    println(t === Topic.SECOND)
    println(t === Topic.FIRST)
    println(t.matches(" wearable PULSE "))
    println(t.matches("wearable battery"))
    println(t.title.contains("wear", ignoreCase = false))
}
