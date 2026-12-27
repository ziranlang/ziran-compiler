package xyz.waozi.sleep

import kotlin.reflect.KProperty

class Counter(var value: Int) {
    operator fun getValue(owner: Any?, prop: KProperty<*>): Int {
        println("read ${prop.name} ${owner == null}")
        return value
    }
    operator fun setValue(owner: Any?, prop: KProperty<*>, next: Int) {
        println("write ${prop.name} $next")
        value = next
    }
}

class Session(val state: Counter) {
    var duration: Int by state
    val snapshot: Int by state
    fun extend() { duration += 5 }
}

fun main() {
    val shared = Counter(10)
    val first = Session(shared)
    val second = Session(Counter(7))
    first.extend()
    println(first.snapshot)
    println(second.duration)
    first.duration = 19
    println(shared.value)
    var draws = 0
    fun build(): Counter { draws++; return Counter(1) }
    var local: Int by build()
    local += 2
    println("$local $draws")
}
