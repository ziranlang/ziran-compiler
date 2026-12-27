package xyz.waozi.sleep

enum class Tone { QUIET, LOUD }
class Level(var value: Float) {
    val audible get() = value > 0f
    val doubled: Float get() { return value * 2f }
}
fun tag(level: Level): Pair<String, Level> = "gain" to level
fun main() {
    val (label, level) = tag(Level(.5f))
    println("$label ${level.audible} ${level.doubled == 1f}")
    level.value = 0f
    println(level.audible)
    val numbered = 2 + 3 to 4 * 2
    println("${numbered.first}/${numbered.second}")
    println(Pair(1, "x").second)
    println(Tone.entries.map { it.name }.joinToString())
    println(Tone.entries[1] === Tone.LOUD)
}
