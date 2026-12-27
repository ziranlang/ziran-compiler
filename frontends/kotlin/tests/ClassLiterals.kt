package sample.sleep

import android.content.pm.ShortcutManager
import android.view.View.MeasureSpec as Measure

fun main() {
    val service = ShortcutManager::class.java
    println(service.name)
    println(service === android.content.pm.ShortcutManager::class.java)
    println(Measure::class.java.name)
    println(Alarm::class.java.name)
    println(Alarm::class.java === sample.sleep.Alarm::class.java)
    println(Alarm::class.java !== ShortcutManager::class.java)
    println(String::class.java.name)
    println(String::class.java === java.lang.String::class.java)
    println(Any::class.java.name)
    println(Int::class.java.name)
    println(Boolean::class.java.name)
    println(Char::class.java.name)
    println(Unit::class.java.name)
}

class Alarm
