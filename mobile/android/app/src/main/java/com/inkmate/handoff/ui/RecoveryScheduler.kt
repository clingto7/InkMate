package com.inkmate.handoff.ui

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/**
 * Single-shot debounce timer for auto-recovery checkpoints, porting the
 * desktop `scheduleCheckpoint` + 700 ms `recoveryTimer` pair in
 * `prototype/desktop/main.cpp`: every stroke, erase, undo, page or document
 * change marks the checkpoint dirty and restarts the one-shot timer, so a
 * burst of edits collapses into a single write ~700 ms after the last one.
 *
 * The checkpoint write itself is injected so JVM tests run the debounce
 * logic against fakes with virtual time.
 */
class RecoveryScheduler(
    private val scope: CoroutineScope,
    private val intervalMs: Long = DEFAULT_INTERVAL_MS,
    /**
     * Returns the checkpoint writer for the current document, or null when no
     * checkpoint is owned (desktop `!recoveryLock` branch). The writer itself
     * captures the notebook snapshot and the claimed checkpoint.
     */
    private val checkpoint: () -> (() -> Unit)?,
) {

    @Volatile
    private var dirty = false

    private var job: Job? = null

    /** Mirrors the desktop `scheduleCheckpoint()`: mark changes and (re)arm the timer. */
    @Synchronized
    fun schedule() {
        dirty = true
        job?.cancel()
        job = scope.launch {
            delay(intervalMs)
            fire()
        }
    }

    /** Writes immediately when changes are pending (desktop `checkpointNotebook`). */
    @Synchronized
    fun fire() {
        job?.cancel()
        job = null
        if (!dirty) return
        val write = checkpoint() ?: return
        dirty = false
        // The writer owns disk IO; a failure simply leaves the next schedule()
        // to retry, like the desktop dirty flag that only clears after success.
        write()
    }

    /** Drops pending changes and stops the timer (desktop `clearCheckpoint`). */
    @Synchronized
    fun clear() {
        dirty = false
        job?.cancel()
        job = null
    }

    companion object {
        /** Desktop recovery timer interval. */
        const val DEFAULT_INTERVAL_MS = 700L
    }
}
