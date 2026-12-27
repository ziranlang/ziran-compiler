internal fun slide(board: String, cell: Int): String {
    val gap = board.indexOf(' ')
    if (cell !in board.indices || kotlin.math.abs(cell % 3 - gap % 3) + kotlin.math.abs(cell / 3 - gap / 3) != 1) return board
    return board.toCharArray().apply { this[gap] = this[cell]; this[cell] = ' ' }.concatToString()
}

fun main() {
    val board = "12345678 "
    println(slide(board, 7))
    println(slide(board, 5))
    println(slide(board, 3))
    val chars = "a🌙b".toCharArray()
    chars.apply { this[size - 1] = '!' }
    println(chars.concatToString())
    println("".toCharArray().concatToString().length)
}
