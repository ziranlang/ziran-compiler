var reads = 0
var checks = 0
fun read(bytes: ByteArray): ByteArray {
    reads++
    return bytes
}
fun allowed(value: Int): Boolean {
    checks++
    return value in 0..100
}
fun sample(bytes: ByteArray) = read(bytes).singleOrNull()?.toInt()?.takeIf { allowed(it) }
fun main() {
    println(sample(byteArrayOf()))
    println(sample(byteArrayOf(1, 2)))
    println(sample(byteArrayOf(-1)))
    println(sample(byteArrayOf(0)))
    println(sample(byteArrayOf(100)))
    println(sample(byteArrayOf(101)))
    println("$reads $checks")
    println(listOf(7).singleOrNull()?.takeIf { n -> n > 0 })
}
