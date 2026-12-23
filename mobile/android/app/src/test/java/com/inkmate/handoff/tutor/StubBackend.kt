package com.inkmate.handoff.tutor

import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

/**
 * In-process stub tutor backend for JVM tests, built on a plain [ServerSocket].
 *
 * `com.sun.net.httpserver` is not visible to Android unit-test compilation (the
 * android.jar bootclasspath hides JDK server modules), so the stub implements the
 * small HTTP surface it needs: one catch-all route, fixed-length JSON bodies and
 * one worker thread per connection so several requests can be in flight (and
 * individually blocked) at the same time, which the late-reply tests rely on.
 */
class StubBackend : AutoCloseable {

    data class RecordedRequest(val method: String, val path: String, val body: String)

    data class StubResponse(val status: Int = 200, val body: String = "{}", val delayMs: Long = 0)

    private val serverSocket = ServerSocket(0, 64, InetAddress.getByName("127.0.0.1"))
    private val pool: ExecutorService = Executors.newCachedThreadPool()

    /** Every request seen so far, in arrival order. */
    val requests: MutableList<RecordedRequest> = CopyOnWriteArrayList()

    /** Routed handler; a response with `delayMs > 0` blocks only that request. */
    @Volatile
    var handler: ((RecordedRequest) -> StubResponse)? = null

    init {
        val acceptor = Thread({ acceptLoop() }, "stub-backend-acceptor")
        acceptor.isDaemon = true
        acceptor.start()
    }

    val baseUrl: String get() = "http://127.0.0.1:${serverSocket.localPort}"

    fun requestsTo(path: String): List<RecordedRequest> = requests.filter { it.path == path }

    private fun acceptLoop() {
        while (!serverSocket.isClosed) {
            val socket = try {
                serverSocket.accept()
            } catch (_: Exception) {
                return
            }
            pool.execute { handle(socket) }
        }
    }

    private fun handle(socket: Socket) {
        try {
            socket.soTimeout = 10_000
            socket.use { open ->
                val input = open.getInputStream().buffered()
                val requestLine = readLine(input) ?: return
                val parts = requestLine.split(" ")
                val method = parts.getOrElse(0) { "GET" }
                val path = parts.getOrElse(1) { "/" }.substringBefore('?')
                var contentLength = 0
                while (true) {
                    val header = readLine(input) ?: break
                    if (header.isEmpty()) break
                    if (header.startsWith("Content-Length", ignoreCase = true)) {
                        contentLength = header.substringAfter(':').trim().toIntOrNull() ?: 0
                    }
                }
                // Content-Length counts bytes; read bytes exactly, then decode UTF-8
                // (char-based reading stalls on multi-byte Chinese request bodies).
                val bodyBytes = if (contentLength > 0) ByteArray(contentLength) else ByteArray(0)
                var read = 0
                while (read < bodyBytes.size) {
                    val n = input.read(bodyBytes, read, bodyBytes.size - read)
                    if (n < 0) break
                    read += n
                }
                val body = String(bodyBytes, 0, read, Charsets.UTF_8)
                val recorded = RecordedRequest(method, path, body)
                requests.add(recorded)
                val response = try {
                    handler?.invoke(recorded) ?: StubResponse()
                } catch (e: Exception) {
                    StubResponse(status = 500, body = "{\"detail\": \"stub handler failed\"}")
                }
                if (response.delayMs > 0) Thread.sleep(response.delayMs)
                val bytes = response.body.toByteArray(Charsets.UTF_8)
                val output = open.getOutputStream()
                output.write("HTTP/1.1 ${response.status} OK\r\n".toByteArray(Charsets.UTF_8))
                output.write("Content-Type: application/json; charset=utf-8\r\n".toByteArray(Charsets.UTF_8))
                output.write("Content-Length: ${bytes.size}\r\n".toByteArray(Charsets.UTF_8))
                output.write("Connection: close\r\n\r\n".toByteArray(Charsets.UTF_8))
                output.write(bytes)
                output.flush()
            }
        } catch (e: Exception) {
            // Client aborts and read timeouts are expected during late-reply races;
            // anything else would silently starve the client, so surface it.
            if (!serverSocket.isClosed) {
                System.err.println("stub backend connection failure: $e")
            }
        }
    }

    private fun readLine(input: java.io.InputStream): String? {
        val sb = StringBuilder()
        while (true) {
            val b = input.read()
            if (b < 0) return if (sb.isEmpty()) null else sb.toString()
            if (b == '\n'.code) break
            if (b != '\r'.code) sb.append(b.toChar())
        }
        return sb.toString()
    }

    override fun close() {
        serverSocket.close()
        pool.shutdownNow()
    }
}

/** Synchronized snapshot list for updates emitted from controller threads. */
fun <T> synchronizedListOf(): MutableList<T> = java.util.Collections.synchronizedList(mutableListOf<T>())
