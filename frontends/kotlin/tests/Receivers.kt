package sample.sleep

import java.io.IOException
import java.time.LocalDate

class Motion {
    companion object {
        @Volatile internal var last = 0L
            private set
    }

    val first by lazy { this@Motion.read() }
    fun read() = last
    fun update(time: Long) { last = time }
    fun addListener(callback: () -> Unit, id: Int) { callback(); println(id) }
}

private fun Motion.report(active: Boolean) {
    this.addListener({
        if (!active) return@addListener
        println(this@report.read())
    }, 7)
}

@Throws(IOException::class)
private fun required(input: String?): String = input ?: throw IOException("missing")

private fun delimiter(ch: Int): Int {
    when (ch) {
        -1, '\n'.code -> return 10
        '\r'.code -> { return 13 }
        else -> return 0
    }
}

fun main() {
    val a = Motion()
    val b = Motion()
    a.update(42L)
    println(b.first)
    a.update(51L)
    println(b.first)
    b.report(false)
    b.report(true)
    println(Motion.last)
    var board: String
    do { board = required("123") } while (board.isBlank())
    println(board[1] - '0')
    println(delimiter(10))
    println(delimiter(13))
    println(delimiter(0))
    try { println(required(null)) } catch (e: IOException) { println(e.message) }
    println(LocalDate.parse("2024-02-29").plusDays(1).toString())
    println(String::class.qualifiedName)
    println(Int::class.java.kotlin === Int::class)
}
