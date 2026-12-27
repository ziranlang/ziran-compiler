class Alarm(val label: String)
fun describe(current: Alarm?): String {
    val alarm = current ?: run { println("stopped"); return "idle" }
    return alarm.label
}
fun main() {
    println(describe(null))
    println(describe(Alarm("ring")))
    println(run { return@run "local" })
}
