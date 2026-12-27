import java.io.ByteArrayInputStream
import java.io.DataInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder.LITTLE_ENDIAN

fun main() {
    val data = ByteBuffer.allocate(10).putShort(-32768).putInt(-2).put("RIFF".toByteArray()).array()
    val view = ByteBuffer.wrap(data)
    require(view.getInt(2) == -2)
    require(view.short.toInt() == -32768)
    require(view.getInt() == -2)
    view.rewind().order(LITTLE_ENDIAN)
    require(view.short.toInt() == 128)
    require(view.getShort(2).toInt() == -1)
    require(String(data, 6, 4, Charsets.US_ASCII) == "RIFF")
    require(String(data, 0, 1, Charsets.US_ASCII) == "�")
    val buffer = ByteBuffer.allocate(12)
    DataInputStream(ByteArrayInputStream(data)).use { input ->
        input.readFully(buffer.array(), 1, view.capacity())
        require(buffer.getInt(3) == -2)
        input.readFully(buffer.array(), 12, 0)
        try {
            input.readFully(buffer.array())
            error("expected EOF")
        } catch (e: IOException) { println("short read") }
    }
}
