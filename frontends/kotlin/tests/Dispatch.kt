import kotlinx.coroutines.*
fun main() {
    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    val cancelled = scope.launch {
        withContext(Dispatchers.Main) { println("incorrect") }
    }
    cancelled.cancel()
    scope.launch {
        val first = withContext(Dispatchers.Main.immediate) { 11 }
        println(first)
        val result = withContext(Dispatchers.Main) {
            println("posted")
            val nested = withContext(Dispatchers.Main) { 5 }
            launch { println("child") }
            nested + 7
        }
        println(result)
        println(cancelled.isCompleted)
    }
    println("inline")
}
