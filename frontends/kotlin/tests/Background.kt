import kotlinx.coroutines.*
import kotlinx.coroutines.Dispatchers as Pool

fun main() {
    val ui = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    val audio = CoroutineScope(SupervisorJob() + Pool.IO.limitedParallelism(1))
    val gate = CompletableDeferred<Int>()
    val cancelled = ui.launch(Dispatchers.IO) { println("cancelled work ran") }
    cancelled.cancel()
    audio.launch {
        println("waiting")
        val value = gate.await()
        println("audio $value")
    }
    audio.launch {
        println("before")
        gate.complete(7)
        println("after")
    }
    ui.launch {
        val result = withContext(Pool.IO) {
            val value = withContext(Dispatchers.Default) { 40 }
            withContext(Dispatchers.Main.immediate) { value + 2 }
        }
        println("result $result")
        try {
            withContext(Dispatchers.IO) { error("read failed") }
        } catch (e: IllegalStateException) { println(e.message) }
        println(cancelled.isCompleted)
    }
    try {
        CoroutineScope(Dispatchers.Default.limitedParallelism(0))
    } catch (e: IllegalArgumentException) { println("bad limit") }
    println("inline")
}
