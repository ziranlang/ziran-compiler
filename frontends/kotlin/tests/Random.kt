package xyz.waozi.sleep
import kotlin.random.Random

class Mixer(val weight: Float)
fun weighted(mix: Mixer, value: Float) = mix.weight * value + .25f
fun main() {
    for (seed in listOf(0, 42, -1, -2147483647)) {
        val random = Random(seed)
        println(random.nextInt())
        println((random.nextFloat() * 16777216).toInt())
    }
    println(Random(4294967297L).nextInt())
    val generator = Random.Default
    println(generator === Random.Default)
    val x = generator.nextFloat()
    println(x >= 0f && x < 1f)
    val a = 16777216f
    println((a + 1f).toInt())
    println((a + 1.0).toInt())
    var b = .1f
    for (i in 0..9) b += .1f
    println((b * 100000000f).toInt())
    println((weighted(Mixer(.23f), .15f) * 100000000f).toInt())
}
