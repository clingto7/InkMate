package com.inkmate.handoff.ui

import com.inkmate.handoff.model.Notebook
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Debounce tests for the auto-recovery timer, mirroring the desktop 700 ms
 * single-shot checkpoint timer: bursts of edits collapse into one write,
 * every restart pushes the write back, and clear drops pending work.
 */
@OptIn(ExperimentalCoroutinesApi::class)
class RecoverySchedulerTest {

    private class FakeCheckpoint {
        var writes = 0
        fun write(notebook: Notebook): String? {
            writes++
            return null
        }
    }

    private fun scheduler(
        backgroundScope: kotlinx.coroutines.CoroutineScope,
        checkpoint: FakeCheckpoint,
        claimed: () -> Boolean = { true },
    ): RecoveryScheduler = RecoveryScheduler(
        scope = backgroundScope,
        intervalMs = 700,
        checkpoint = {
            if (claimed()) {
                { checkpoint.write(Notebook.create()) }
            } else {
                null
            }
        },
    )

    @Test
    fun `a burst of edits writes once after the debounce interval`() = runTest {
        val checkpoint = FakeCheckpoint()
        val scheduler = scheduler(backgroundScope, checkpoint)

        repeat(5) { scheduler.schedule() }
        advanceTimeBy(699)
        assertEquals("write before the interval elapsed", 0, checkpoint.writes)
        advanceTimeBy(100)
        assertEquals("write after the interval elapsed", 1, checkpoint.writes)
    }

    @Test
    fun `each schedule restarts the single-shot timer`() = runTest {
        val checkpoint = FakeCheckpoint()
        val scheduler = scheduler(backgroundScope, checkpoint)

        scheduler.schedule()
        advanceTimeBy(650)
        scheduler.schedule()
        advanceTimeBy(650)
        assertEquals("restart pushed the write past the first deadline", 0, checkpoint.writes)
        advanceTimeBy(100)
        assertEquals(1, checkpoint.writes)
    }

    @Test
    fun `clear drops pending changes without writing`() = runTest {
        val checkpoint = FakeCheckpoint()
        val scheduler = scheduler(backgroundScope, checkpoint)

        scheduler.schedule()
        scheduler.clear()
        advanceTimeBy(5000)
        assertEquals(0, checkpoint.writes)
    }

    @Test
    fun `no claimed checkpoint writes nothing and stays healthy`() = runTest {
        val checkpoint = FakeCheckpoint()
        var claimed = true
        val scheduler = scheduler(backgroundScope, checkpoint) { claimed }

        scheduler.schedule()
        advanceTimeBy(800)
        assertEquals(1, checkpoint.writes)

        claimed = false
        scheduler.schedule()
        advanceTimeBy(800)
        assertEquals("unclaimed checkpoint must not write", 1, checkpoint.writes)

        claimed = true
        scheduler.schedule()
        advanceTimeBy(800)
        assertEquals("scheduler remains usable after an unclaimed round", 2, checkpoint.writes)
    }

    @Test
    fun `fire writes immediately when changes are pending`() = runTest {
        val checkpoint = FakeCheckpoint()
        val scheduler = scheduler(backgroundScope, checkpoint)

        scheduler.schedule()
        scheduler.fire()
        assertEquals(1, checkpoint.writes)
        advanceTimeBy(2000)
        assertEquals("debounce job was cancelled by the immediate fire", 1, checkpoint.writes)
        assertTrue(checkpoint.writes >= 1)
    }
}
