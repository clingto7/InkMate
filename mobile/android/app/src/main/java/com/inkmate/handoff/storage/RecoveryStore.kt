package com.inkmate.handoff.storage

import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.sha256Hex
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream

/**
 * Auto-recovery checkpoints for unsaved notebooks, ported from the desktop
 * `prototype/desktop/recovery.{h,cpp}` implementation.
 *
 * Envelope layout (desktop parity):
 *  - `{"format":"inkmate-recovery","version":1,"sourcePath":...,"notebook":{...}}`
 *    inlines the notebook JSON with its embedded PDF (v1).
 *  - PDFs of 1 MiB or more switch the envelope to `"version":2` and reference
 *    a content-addressed sidecar blob `blobs/<sha256>.pdf` instead, so each
 *    checkpoint stays a few kilobytes. The notebook object is written without
 *    the base64 payload.
 *
 * Locking mirrors the desktop `QLockFile` protocol: acquiring a checkpoint
 * creates `<checkpoint>.lock` holding the owner's PID. A checkpoint whose
 * lock is still held by a live session is hidden from [pending] and cannot
 * be written or removed by another claim. Locks orphaned by a crashed
 * process are detected through PID liveness and can be reclaimed, so recovery
 * still finds them on the next launch.
 *
 * PID discovery and liveness probing are injectable because the Android SDK
 * lacks `java.lang.ProcessHandle`: the defaults read `/proc/self/status` and
 * `/proc/<pid>`, while JVM unit tests inject `ProcessHandle`-based providers.
 */
class RecoveryStore(
    val rootDirectory: File,
    private val pidProvider: () -> Long = DEFAULT_PID_PROVIDER,
    private val processAlive: (Long) -> Boolean = DEFAULT_PROCESS_ALIVE,
) {

    /** A held claim on one checkpoint file; release it to free the checkpoint. */
    class RecoveryClaim internal constructor(
        val checkpointPath: File,
        private val lockFile: File,
    ) {
        @Volatile
        internal var locked: Boolean = true
            private set

        /** True while this claim still owns the checkpoint's lock. */
        val isLocked: Boolean get() = locked

        /** Frees the checkpoint so other sessions can claim or recover it. */
        fun release() {
            if (locked) {
                locked = false
                lockFile.delete()
            }
        }

        internal fun owns(path: File): Boolean {
            if (!locked) return false
            val expected = File(path.absolutePath + LOCK_SUFFIX)
            return expected == lockFile
        }
    }

    /**
     * Dirty-flag wrapper around one owned checkpoint. The caller decides the
     * checkpoint cadence (the desktop uses a 700 ms single-shot timer): mark
     * changes with [schedule], then invoke [checkpoint] whenever the chosen
     * timer fires. [clear] removes the checkpoint after a clean save or a
     * confirmed close, matching the desktop clearCheckpoint() semantics.
     */
    class Checkpoint internal constructor(
        private val store: RecoveryStore,
        val path: File,
        val claim: RecoveryClaim,
    ) {
        /** Destination path of the notebook file this checkpoint backs up. */
        var sourcePath: String? = null

        @Volatile
        private var dirty = false

        /** Mirrors the desktop scheduleCheckpoint(): changes are pending. */
        fun schedule() {
            dirty = true
        }

        /**
         * Writes the checkpoint when changes are pending; null on success.
         * The dirty flag is only cleared after a successful write, so a
         * failed write is retried on the next timer tick.
         */
        fun checkpoint(notebook: Notebook): String? {
            if (!dirty || !claim.isLocked) return null
            val error = store.write(path, notebook, claim, sourcePath)
            if (error == null) dirty = false
            return error
        }

        /** Discards the checkpoint file and its unreferenced blobs. */
        fun clear(): Boolean {
            val removed = store.remove(path, claim)
            dirty = false
            return removed
        }
    }

    /** Result of reading one checkpoint file. */
    data class ReadResult(
        val notebook: Notebook?,
        val sourcePath: String?,
        val error: String?,
    )

    /**
     * Path of the checkpoint for one notebook/session pair. Unsafe characters
     * are folded to underscores so the file name stays portable.
     */
    fun checkpointPath(notebookId: String, sessionId: String): File {
        val safeId = notebookId.replace(UNSAFE_PATH_CHARS, "_")
        val safeSession = sessionId.replace(UNSAFE_PATH_CHARS, "_")
        return File(rootDirectory, "$safeId-$safeSession$CHECKPOINT_SUFFIX")
    }

    /**
     * Claims the checkpoint exclusively; null when another live session owns
     * it. Creates the root directory as a side effect, like the desktop.
     */
    fun acquire(path: File): RecoveryClaim? {
        if (!rootDirectory.isDirectory && !rootDirectory.mkdirs()) return null
        val lockFile = File(path.absolutePath + LOCK_SUFFIX)
        if (!createLockFile(lockFile)) return null
        return RecoveryClaim(path, lockFile)
    }

    /**
     * Atomically writes [notebook] into the checkpoint [path]. Returns null
     * on success, otherwise an error message. The claim must own [path].
     */
    fun write(path: File, notebook: Notebook, claim: RecoveryClaim, sourcePath: String? = null): String? {
        if (!claim.owns(path)) return "Recovery checkpoint is not owned by this session"
        if (!rootDirectory.isDirectory && !rootDirectory.mkdirs()) {
            return "Cannot create recovery directory"
        }
        val embeddedPdf = notebook.embeddedPdf
        val envelope = JSONObject()
            .put(FORMAT, "inkmate-recovery")
            .put(VERSION, 1)
            .put(SOURCE_PATH, sourcePath ?: "")
        if (embeddedPdf != null && embeddedPdf.size >= PDF_BLOB_THRESHOLD) {
            val blobSha = sha256Hex(embeddedPdf)
            val blobDir = File(rootDirectory, BLOB_DIRECTORY)
            if (!blobDir.isDirectory && !blobDir.mkdirs()) {
                return "Cannot create recovery blob directory"
            }
            val blobPath = File(blobDir, "$blobSha.pdf")
            if (!blobPath.isFile || blobPath.length() != embeddedPdf.size.toLong()) {
                val error = writeAtomically(blobPath, embeddedPdf)
                if (error != null) return error
            }
            envelope.put(VERSION, 2)
                .put(PDF_BLOB_SHA256, blobSha)
                .put(NOTEBOOK, notebook.toJson(includeEmbeddedPdf = false))
        } else {
            envelope.put(NOTEBOOK, notebook.toJson(includeEmbeddedPdf = true))
        }
        return writeAtomically(path, envelope.toString().toByteArray(Charsets.UTF_8))
    }

    /**
     * Reads a checkpoint file, resolving a v2 sidecar blob into the notebook's
     * external PDF. Works without holding the claim, like the desktop reader.
     */
    fun read(path: File): ReadResult {
        val envelope = try {
            JSONObject(path.readBytes().toString(Charsets.UTF_8))
        } catch (e: Exception) {
            return ReadResult(null, null, "Cannot read recovery checkpoint: ${e.message}")
        }
        val version = envelope.optInt(VERSION, 0)
        if (envelope.optString(FORMAT) != "inkmate-recovery" || (version != 1 && version != 2)) {
            return ReadResult(null, null, "Unsupported recovery format")
        }
        var externalPdf: ByteArray? = null
        if (version == 2) {
            val blobSha = envelope.optString(PDF_BLOB_SHA256)
            if (!SHA256_PATTERN.matches(blobSha)) {
                return ReadResult(null, null, "Invalid recovery PDF blob checksum")
            }
            val blobFile = File(File(rootDirectory, BLOB_DIRECTORY), "$blobSha.pdf")
            externalPdf = try {
                blobFile.readBytes()
            } catch (e: Exception) {
                return ReadResult(null, null, "Cannot read recovery PDF blob: ${e.message}")
            }
        }
        val notebookJson = envelope.optJSONObject(NOTEBOOK)
            ?: return ReadResult(null, null, "Recovery checkpoint has no notebook")
        val (notebook, error) = Notebook.fromJson(notebookJson.toString(), externalPdf)
        return ReadResult(notebook, envelope.optString(SOURCE_PATH), error)
    }

    /**
     * Removes a checkpoint owned by [claim] and garbage-collects sidecar
     * blobs that no remaining checkpoint references. Returns false when the
     * claim does not own [path] (desktop parity).
     */
    fun remove(path: File, claim: RecoveryClaim): Boolean {
        if (!claim.owns(path)) return false
        val removed = if (path.isFile) path.delete() else true
        garbageCollectBlobs()
        return removed
    }

    /**
     * Checkpoints that no live session holds, oldest first. Claiming one of
     * them is a prerequisite for reading or removing it (desktop parity).
     */
    fun pending(): List<File> {
        val files = rootDirectory.listFiles { file ->
            file.isFile && file.name.endsWith(CHECKPOINT_SUFFIX)
        } ?: return emptyList()
        val sorted = files.sortedWith(compareBy<File> { it.lastModified() }.thenBy { it.name })
        val available = mutableListOf<File>()
        for (candidate in sorted) {
            // Probe the lock like the desktop pending(): a candidate is
            // listed only when no live session holds it, and the probe claim
            // is released immediately.
            val claim = acquire(candidate)
            if (claim != null) {
                claim.release()
                available.add(candidate)
            }
        }
        return available
    }

    /** Convenience: claim plus schedule/cadence handle for one checkpoint. */
    fun openCheckpoint(path: File, sourcePath: String?): Checkpoint? {
        val claim = acquire(path) ?: return null
        return Checkpoint(this, path, claim).also { it.sourcePath = sourcePath }
    }

    private fun garbageCollectBlobs() {
        val blobDir = File(rootDirectory, BLOB_DIRECTORY)
        if (!blobDir.isDirectory) return
        val referenced = mutableSetOf<String>()
        rootDirectory.listFiles { file -> file.isFile && file.name.endsWith(CHECKPOINT_SUFFIX) }
            ?.forEach { entry ->
                try {
                    val sha = JSONObject(entry.readBytes().toString(Charsets.UTF_8))
                        .optString(PDF_BLOB_SHA256)
                    if (sha.isNotEmpty()) referenced.add("$sha.pdf")
                } catch (_: Exception) {
                    // Unreadable checkpoints reference nothing.
                }
            }
        blobDir.listFiles { file -> file.isFile && file.name.endsWith(".pdf") }
            ?.forEach { blob ->
                if (blob.name !in referenced) blob.delete()
            }
    }

    private fun createLockFile(lockFile: File): Boolean {
        if (!lockFile.createNewFile()) {
            // The lock exists: reclaim it only when its owner process is gone.
            val pid = lockFile.readText().trim().toLongOrNull() ?: return false
            if (pid == pidProvider() || processAlive(pid)) return false
            if (!lockFile.delete() || !lockFile.createNewFile()) return false
        }
        return try {
            lockFile.writeText(pidProvider().toString())
            true
        } catch (_: Exception) {
            lockFile.delete()
            false
        }
    }

    private fun writeAtomically(target: File, bytes: ByteArray): String? {
        val temp = File(target.parentFile ?: File("."), target.name + TEMP_SUFFIX)
        return try {
            FileOutputStream(temp).use { out ->
                out.write(bytes)
                out.fd.sync()
            }
            if (target.isFile && !target.delete()) {
                return "Cannot replace the existing recovery file"
            }
            if (!temp.renameTo(target)) {
                return "Cannot finalize the recovery write"
            }
            null
        } catch (e: Exception) {
            temp.delete()
            "Cannot write the recovery file: ${e.message}"
        }
    }

    private fun directoryFor(target: File): File = target.parentFile ?: File(".")

    companion object {
        const val CHECKPOINT_SUFFIX = ".recovery.json"
        const val LOCK_SUFFIX = ".lock"
        const val BLOB_DIRECTORY = "blobs"

        /** PDFs at or above this size are stored as sidecar blobs (desktop parity). */
        const val PDF_BLOB_THRESHOLD: Int = 1024 * 1024

        private const val FORMAT = "format"
        private const val VERSION = "version"
        private const val SOURCE_PATH = "sourcePath"
        private const val PDF_BLOB_SHA256 = "pdfBlobSha256"
        private const val NOTEBOOK = "notebook"
        private const val TEMP_SUFFIX = ".tmp"

        private val SHA256_PATTERN = Regex("^[0-9a-fA-F]{64}$")
        private val UNSAFE_PATH_CHARS = Regex("[^A-Za-z0-9-]")

        /**
         * Reads the PID from `/proc/self/status` (Android and Linux). When
         * `/proc` is unavailable the per-process `Runtime` identity serves as
         * a stable stand-in: unique per process, constant within one process.
         */
        private val DEFAULT_PID_PROVIDER: () -> Long = {
            runCatching {
                File("/proc/self/status").readLines()
                    .firstOrNull { it.startsWith("Pid:") }
                    ?.substringAfter(':')
                    ?.trim()
                    ?.toLongOrNull()
            }.getOrNull() ?: Runtime.getRuntime().hashCode().toLong()
        }

        /** A PID is alive when its `/proc` entry exists (Android and Linux). */
        private val DEFAULT_PROCESS_ALIVE: (Long) -> Boolean = { pid ->
            runCatching { File("/proc/$pid").isDirectory }.getOrDefault(false)
        }
    }
}
