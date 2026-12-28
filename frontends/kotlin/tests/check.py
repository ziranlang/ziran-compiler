"""Exercise the SDK driver and run the serialized Kotlin programs."""
from pathlib import Path
import os
import subprocess
import tempfile


fixtures = Path(__file__).resolve().parent
sdk = fixtures.parents[4]
with tempfile.TemporaryDirectory(prefix="kotlin-zx-") as scratch:
    for name, expected in [
        ("BinaryInput.kt", "short read\n"),
        ("Tiles.kt", "1234567 8\n12345 786\n12345678 \na🌙!\n0\n"),
        ("Grid.kt", "3 low=2, high=1\n0 2\n1364897781 5\n1460615663 1\n-2147483648 0\n"
                    "0\n1\n8\nZ\nA\ninvalid digit\ninvalid digit\ninvalid radix\n2\n-2\n0\nzero\n"),
        ("Patterns.kt", 'HH:mm\nMMM d, HH:mm:ss xxx\na1b\nouter inner11\nnested 42\ndone\n'),
        ("Labels.kt", '3–19\nStrong (6–25)\nlocal… 3° · 19%\n3🌙19\n'),
        ("Dispatch.kt", "11\ninline\nposted\nchild\n12\ntrue\n"),
        ("Background.kt", "bad limit\ninline\nwaiting\nbefore\nafter\naudio 7\nresult 42\nread failed\ntrue\n"),
        ("Required.kt", '0\nfalse\nSleep log\nRequired value was null.\nMissing entry\nMissing state\n2\n'),
        ("Selectors.kt", "2\n3\n1200\n42\n3\nnull\nnull\nempty\nno match\n14\n16\n2\nblank\ndata\n4\n0, 1, 2, 0, 1\n2\n-4\nnull\nno min\n1360\n4\n-3\nNaN\n3\n2\n1\n4\n4\n1\n-1\n640\n1360\nnull\n640\n1362\n-1\n0\n-2\n1\n2\n-4\n-2\n13, 11, 23, 21\n11, 21, 13, 23\n13, 23, 11, 21\n13, 21, 11, 23\n1, 2, 3, 4\n★☀♥♫\n1, 4\n"),
        ("Receivers.kt", "42\n42\n7\n51\n7\n51\n2\n10\n13\n0\nmissing\n2024-03-01\nkotlin.String\ntrue\n"),
        ("Bounds.kt", "1\n2\n0\n2\n2\n2\n1.25\n0.25\n5 251 0 65534\n0.125\n4\n-1\n-7\n2147483647\nempty\n"
                      "NFC\ntag::key\nNFC\nmissing\nNFC::tag::key\nexpired\n"),
        ("Callbacks.kt", "[[1, 2], []]\nready\n-1 1\n0/0/A|1/1/B|2/1/C|3/3/D\nDBCA\n0, 1, 2, 3\n2\na, a, b\n11, 22/12, 23\n"),
        ("Characters.kt", "9\n4\n0\n2\n2 1\n"),
        ("ClassLiterals.kt", "android.content.pm.ShortcutManager\ntrue\nandroid.view.View$MeasureSpec\n"
                             "sample.sleep.Alarm\ntrue\ntrue\njava.lang.String\ntrue\njava.lang.Object\n"
                             "int\nboolean\nchar\nkotlin.Unit\n"),
        ("Decimal.kt", "3 8 3\n" + "null\n" * 10 + "0\n27\n2147483647\n-2147483648\nnull\nnull\n"
                       "true\nfalse\ntrue\nfalse\ntrue\n"),
        ("Delegation.kt", "24\nvalue\nfalse\n"),
        ("Division.kt", "2h 5m\n0h 59m\n2\n-3 -3 3 0\n8\n-3\n3\n-2147483648\n2500000000\n"
                        "3.5 -3.5 3.5 3.5\nzero\n"),
        ("Initialization.kt", '0\n1\n1\n1\n7\ninside 7\nouter\nring\nglow\n4-9\n4\n5\n0, 8, 2, 3\n199\nmissing\n'),
        ("Hours.kts", "420\n"),
        ("Enums.kt", "1 SECOND Wearable\ntrue\nfalse\ntrue\nfalse\nfalse\n"),
        ("Properties.kt", "read duration false\nwrite duration 15\nread snapshot false\n15\n"
                          "read duration false\n7\nwrite duration 19\n19\nread local true\n"
                          "write local 3\nread local true\n3 1\n"),
        ("Random.kt", "-1934310868\n5504686\n972016666\n6799136\n-280203964\n12418104\n"
                      "-1927351111\n4132666\n-1865362475\ntrue\ntrue\n16777216\n16777217\n110000016\n28450000\n"),
        ("Pairs.kt", "gain true true\nfalse\n5/8\nx\nQUIET, LOUD\ntrue\n"),
        ("Shorts.kt", "32766\n32767\n-32768\n-32767\n5\n0, 0\n0\n-32768\n32767\nnegative\nFailed requirement.\n"),
        ("Sets.kt", "3|2|1\ntrue\nfalse\n0\nb-a-c\n"),
        ("Local.kt", "1/2/2/3\nitem0|item1|item2\n0\nnegative\n4\n"),
        ("RunReturn.kt", "stopped\nidle\nring\nlocal\n"),
        ("Nullable.kt", "null\nnull\nnull\n0\n100\nnull\n6 4\n7\n"),
        ("Main.kt", "yes 14 29\n4|9|16\n"),
        ("Templates.kt", "61,2,992,1000\n75\n} done\nraw 1|2\nnested value 3\n$literal\n"),
        ("Features.kt", "1 17\n7\n3\n"),
    ]:
        image = Path(scratch) / f"{name}.zx"
        subprocess.run([sdk / "ziran", "build", fixtures / name, "--target", "zx",
                        "-o", image], cwd=sdk, check=True)
        output = subprocess.check_output([sdk / "ziran", "run", image], cwd=sdk,
                                         text=True, timeout=15)
        if output != expected:
            raise AssertionError((name, output, expected))
    image = Path(scratch) / "Format.zx"
    subprocess.run([sdk / "build/ziran-compile", "source", fixtures / "Format.kt", "-o", image],
                   cwd=sdk, check=True)
    for locale, expected in [
        ("en_US.UTF-8", 'Rating 4.3 / 5 · 4 rated\nStop · 1234:03\n-1.3 ms · average of 7 nightly values\n'
                        '-005 · 120 · 1.24%\n4.0\n04 minutes\n-0.0 · 3 ·    -3\n80%\n3.500000\n1/2\n'),
        ("de_DE.UTF-8", 'Rating 4,3 / 5 · 4 rated\nStop · 1234:03\n-1,3 ms · average of 7 nightly values\n'
                        '-005 · 120 · 1,24%\n4,0\n04 minutes\n-0,0 · 3 ·    -3\n80%\n3,500000\n1/2\n'),
    ]:
        output = subprocess.check_output([sdk / "build/ziran-run", image], cwd=sdk,
                                         env=dict(os.environ, LC_ALL=locale), text=True, timeout=15)
        if output != expected:
            raise AssertionError((locale, output, expected))
    invalid = Path(scratch) / "Invalid.kt"
    invalid.write_text("fun main() { val x = }\n")
    result = subprocess.run([sdk / "ziran", "build", invalid, "--target", "zx", "-o",
                             Path(scratch) / "Invalid.zx"], cwd=sdk, capture_output=True)
    if result.returncode == 0 or b"expected identifier" not in result.stderr:
        raise AssertionError(result)

    for prefix in ("", "import android.content.pm.Missing\n"):
        invalid.write_text(prefix + "fun main() { println(Missing::class.java.name) }\n")
        result = subprocess.run([sdk / "build/ziran-compile", "source", invalid, "-o",
                                 Path(scratch) / "Missing.zx"], cwd=sdk, capture_output=True)
        if result.returncode == 0 or b"unresolved Kotlin class" not in result.stderr:
            raise AssertionError(result)

    for source, diagnostic in [
        ("class Empty { val count: Int }", b"property must be initialized"),
        ("class Early { val count: Int; init { count = count + 1 } }", b"read before initialization"),
        ("fun f() = List(2) { return@wrong 1 }", b"unresolved lambda return label"),
        ("enum class Color { RED, BLUE; fun code() = when (this) { RED -> 1 } }", b"missing when branch"),
        ("import androidx.room.*\n@Entity data class Row(val a: Int)", b"requires a primary key"),
        ("import androidx.room.*\n@Entity data class Row(@PrimaryKey val a: Long?)", b"invalid Room column"),
        ("import androidx.room.*\n@Entity data class Row(@PrimaryKey val a: Long, @PrimaryKey val b: Long)", b"duplicate Room"),
        ("import androidx.room.*\n@Database(entities=[Row::class],version=2,autoMigrations=[AutoMigration(from=1,to=3)]) abstract class Db : RoomDatabase()", b"expected '2'"),
        ("class Box { fun f() = this@Missing }", b"unknown Kotlin receiver label"),
        ("fun f() { var x: Int\n x = x + 1 }", b"variable read before initialization"),
        ("fun f(s: String) = when(s) { true -> 1; false -> 0; null -> 2 }", b"expected 'else'"),
        ("fun f(x: Any) = x.missing", b"unknown member of Any: missing"),
        ("class A { suspend fun readNow() = 1 }\nfun f(x: Any) = x.readNow()", b"unknown member of Any: readNow"),
        ("class A { suspend fun readNow() = 1 }\nclass B(val a: A)\nfun f(b: B) = b.a.readNow()", b"suspend call outside suspend function"),
        ("suspend fun task() = 1\nfun f() = task()", b"suspend call outside suspend function"),
    ]:
        invalid.write_text(source + "\n")
        result = subprocess.run([sdk / "build/ziran-compile", "check", invalid],
                                cwd=sdk, capture_output=True, timeout=15)
        if result.returncode != 1 or diagnostic not in result.stderr:
            raise AssertionError((source, diagnostic, result))
