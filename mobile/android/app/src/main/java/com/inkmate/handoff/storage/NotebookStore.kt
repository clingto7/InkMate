package com.inkmate.handoff.storage

import com.inkmate.handoff.model.Notebook
import java.io.File
import java.io.FileOutputStream

/**
 * File-backed access to portable `.inkmate` v3 notebooks, ported from the
 * desktop save/open flow (`prototype/desktop/main.cpp` saveNotebook/openNotebook).
 *
 * Saves are atomic: the payload is written to a sibling temporary file first
 * and then renamed onto the target, so a crash mid-write can never leave a
 * half-written notebook behind. Loading delegates to [Notebook.fromJson],
 * including the desktop `externalPdf` override used to open a file whose
 * embedded PDF is supplied from outside the JSON document.
 */
class NotebookStore(private val directory: File) {

    /**
     * All notebook files in the store directory, newest modification first.
     * Modification-time ties fall back to reverse name order so the listing
     * stays deterministic.
     */
    fun listNotebooks(): List<File> {
        val files = directory.listFiles { file -> file.isFile && file.name.hasInkMateSuffix() }
            ?: return emptyList()
        return files.sortedWith(compareByDescending<File> { it.lastModified() }.thenByDescending { it.name })
    }

    /** Path of the most recently modified notebook, or null when none exist. */
    fun latestNotebookPath(): File? = listNotebooks().firstOrNull()

    /**
     * Atomically saves the notebook as v3 JSON (indented, mirroring the
     * desktop writer). Returns null on success, otherwise an error message.
     */
    fun save(notebook: Notebook, target: File): String? {
        val parent = target.parentFile
        if (parent != null && !parent.isDirectory && !parent.mkdirs()) {
            return "Cannot create the notebook directory"
        }
        val bytes = notebook.toJson().toString(2).toByteArray(Charsets.UTF_8)
        val temp = File(parent ?: directory, target.name + TEMP_SUFFIX)
        try {
            FileOutputStream(temp).use { out ->
                out.write(bytes)
                out.fd.sync()
            }
            if (target.exists() && !target.delete()) {
                return "Cannot replace the existing notebook file"
            }
            if (!temp.renameTo(target)) {
                return "Cannot finalize the notebook save"
            }
        } catch (e: Exception) {
            temp.delete()
            return "Cannot write the notebook file: ${e.message}"
        }
        return null
    }

    /**
     * Loads a notebook from [file]. When [externalPdf] is non-null and
     * non-empty it replaces the embedded PDF before the v2+ checksum check,
     * matching the desktop `fromJson(externalPdf=...)` semantics. Mirrors the
     * model reader: notebook plus null error on success, null plus an error
     * message otherwise.
     */
    fun load(file: File, externalPdf: ByteArray? = null): Pair<Notebook?, String?> {
        val text = try {
            file.readBytes().toString(Charsets.UTF_8)
        } catch (e: Exception) {
            return null to "Cannot read the notebook file: ${e.message}"
        }
        return Notebook.fromJson(text, externalPdf)
    }

    /** Loads the most recently modified notebook; null when the store is empty. */
    fun loadLatest(externalPdf: ByteArray? = null): Pair<Notebook?, String?>? =
        latestNotebookPath()?.let { load(it, externalPdf) }

    private fun String.hasInkMateSuffix(): Boolean =
        endsWith(NOTEBOOK_SUFFIX, ignoreCase = true)

    companion object {
        const val NOTEBOOK_SUFFIX = ".inkmate"
        const val TEMP_SUFFIX = ".tmp"
    }
}
