package com.inkmate.handoff.pdf

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Lazy-window kernel tests: the planner mirrors desktop `ensurePdfPageWindow`
 * (radius 3 prefetch, keep radius 16), the scheduler mirrors
 * `PdfRenderSession::requestPage` dedupe/prioritization with at most 3
 * outstanding renders, and the coordinator lets a fake page source drive the
 * whole lifecycle the way the desktop tests do.
 */
class RenderWindowTest {

    // ---------------------------------------------------------- planner

    @Test
    fun plansTheCurrentPagePlusRadiusThreeWindow() {
        val planner = RenderWindowPlanner()
        val plan = planner.plan(30, 61, cached = emptySet(), inFlight = emptySet())
        assertEquals(
            listOf(30, 31, 29, 32, 28, 33, 27),
            plan.requests.map { it.pageIndex },
        )
        assertEquals(listOf(true, true, true, false, false, false, false), plan.requests.map { it.highPriority })
        assertTrue(plan.evictions.isEmpty())
    }

    @Test
    fun skipsCachedAndInFlightPages() {
        val plan = RenderWindowPlanner().plan(30, 61, cached = setOf(29, 31), inFlight = setOf(30))
        assertEquals(listOf(32, 28, 33, 27), plan.requests.map { it.pageIndex })
    }

    @Test
    fun clampsTheWindowToTheDocument() {
        val plan = RenderWindowPlanner().plan(2, 61, emptySet(), emptySet())
        assertEquals(listOf(2, 3, 1, 4, 0, 5), plan.requests.map { it.pageIndex })
        val end = RenderWindowPlanner().plan(60, 61, emptySet(), emptySet())
        assertEquals(listOf(60, 59, 58, 57), end.requests.map { it.pageIndex })
    }

    @Test
    fun evictsPagesOutsideTheKeepRadius() {
        val planner = RenderWindowPlanner()
        val plan = planner.plan(30, 61, cached = setOf(0, 10, 14, 46, 47, 60), inFlight = emptySet())
        assertEquals(listOf(0, 10, 47, 60), plan.evictions) // 14 and 46 stay (|d| = 16)
        val empty = planner.plan(-1, 61, cached = setOf(0), inFlight = emptySet())
        assertTrue(empty.requests.isEmpty())
        assertTrue(empty.evictions.isEmpty())
    }

    // -------------------------------------------------------- scheduler

    @Test
    fun dispatchesAtMostThreeRendersWithPriorityOrder() {
        val scheduler = PrefetchScheduler()
        val requests = listOf(30, 31, 29).map { RenderRequest(it, highPriority = true) } +
            listOf(32, 28, 33, 27).map { RenderRequest(it, highPriority = false) }
        val dispatched = scheduler.dispatch(requests)
        assertEquals(listOf(30, 31, 29), dispatched)
        assertEquals(3, scheduler.inFlightCount)
        assertTrue(scheduler.isQueued(30))
        assertFalse(scheduler.isQueued(28))
    }

    @Test
    fun completionFreesSlotsAndAllowsRetry() {
        val scheduler = PrefetchScheduler()
        scheduler.dispatch(listOf(RenderRequest(30, highPriority = true)))
        scheduler.complete(30)
        assertEquals(0, scheduler.inFlightCount)
        val again = scheduler.dispatch(listOf(RenderRequest(30, highPriority = true)))
        assertEquals(listOf(30), again)
    }

    @Test
    fun duplicateRequestsAreDeduplicated() {
        val scheduler = PrefetchScheduler(maxInFlight = 3)
        scheduler.dispatch(listOf(RenderRequest(30, highPriority = true)))
        val again = scheduler.dispatch(listOf(RenderRequest(30, highPriority = true)))
        assertTrue(again.isEmpty())
        assertEquals(1, scheduler.inFlightCount)
    }

    // ------------------------------------------------------------- cache

    @Test
    fun cacheEvictsLeastRecentlyUsedBeyondCapacity() {
        val cache = LruCachePolicy()
        for (page in 0 until LruCachePolicy.DEFAULT_CAPACITY) {
            assertTrue(cache.record(page).isEmpty())
        }
        assertEquals(LruCachePolicy.DEFAULT_CAPACITY, cache.size)
        // Touch page 0 so page 1 becomes the least recently used.
        cache.touch(0)
        assertEquals(listOf(1), cache.record(16))
        assertTrue(cache.contains(0))
        assertFalse(cache.contains(1))
    }

    // ------------------------------------------------------- coordinator

    @Test
    fun fakePageSourceLifecycleThroughTheCoordinator() {
        val coordinator = RenderWindowCoordinator()
        // First look at page 30: center + high-priority neighbors dispatched.
        val first = coordinator.onPageChanged(30, 61)
        assertEquals(30, first.centerDispatched)
        assertEquals(listOf(30, 31, 29), first.dispatched)
        assertTrue(first.evicted.isEmpty())

        // Fake "page rendered" callbacks (the desktop pageRendered signal).
        coordinator.onRenderCompleted(30)
        coordinator.onRenderCompleted(31)
        coordinator.onRenderCompleted(29)
        assertEquals(setOf(30, 31, 29), coordinator.cachedPages())

        // Move one page forward: the non-cached window is 32..34 (29..31 cached).
        // Priority dispatch caps outstanding renders at three.
        val second = coordinator.onPageChanged(31, 61)
        assertEquals(listOf(32, 33, 34), second.dispatched)
        assertTrue(second.evicted.isEmpty())

        // A failed render frees its slot; the next window change retries it.
        coordinator.onRenderFailed(32)
        val retried = coordinator.onPageChanged(31, 61)
        assertTrue(retried.dispatched.contains(32))

        // Jump far away: completed pages outside the keep radius are evicted.
        // Finish the remaining prefetches first so all slots are free and a
        // full three-render window dispatches around the new center.
        coordinator.onRenderCompleted(32)
        coordinator.onRenderCompleted(33)
        coordinator.onRenderCompleted(34)
        val jump = coordinator.onPageChanged(50, 61)
        // 34 stays: |34 - 50| = 16 is exactly at the keep radius.
        assertEquals(setOf(29, 30, 31, 32, 33), jump.evicted.toSet())
        assertEquals(listOf(50, 51, 49), jump.dispatched)
        assertEquals(50, jump.dispatched.first())
    }

    @Test
    fun invalidateDropsCacheAndFlightBookkeeping() {
        val coordinator = RenderWindowCoordinator()
        coordinator.onPageChanged(10, 61)
        coordinator.onRenderCompleted(10)
        coordinator.invalidate(10)
        assertFalse(coordinator.cachedPages().contains(10))
    }

    @Test
    fun outOfRangeCentersProduceNoops() {
        val coordinator = RenderWindowCoordinator()
        val update = coordinator.onPageChanged(99, 61)
        assertNull(update.centerDispatched)
        assertTrue(update.dispatched.isEmpty())
    }
}
