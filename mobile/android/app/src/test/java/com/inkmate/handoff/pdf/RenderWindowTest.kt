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
 * outstanding renders, the cache mirrors the desktop cost-bounded `QCache`
 * (96 MB of decoded bytes, LRU eviction, oversize pages refused), and the
 * coordinator lets a fake page source drive the whole lifecycle the way the
 * desktop tests do.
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
    fun cacheAccumulatesCostAndEvictsLeastRecentlyUsedOverBudget() {
        val cache = CostLruCachePolicy(budgetBytes = 250)
        cache.record(0, 100)
        cache.record(1, 100)
        assertEquals(200, cache.cachedCostBytes)
        assertEquals(2, cache.size)
        // Recording page 2 would exceed the budget: page 0 (LRU) is evicted.
        val record = cache.record(2, 100)
        assertTrue(record.cached)
        assertEquals(listOf(0), record.evicted)
        assertEquals(setOf(1, 2), cache.keys())
        assertEquals(200, cache.cachedCostBytes)
        // Touch page 1 so page 2 becomes the least recently used.
        cache.touch(1)
        assertEquals(listOf(2), cache.record(3, 100).evicted)
        assertTrue(cache.contains(1))
        assertFalse(cache.contains(2))
        assertEquals(200, cache.cachedCostBytes)
    }

    @Test
    fun cacheNeverHoldsAPageLargerThanTheBudget() {
        val cache = CostLruCachePolicy(budgetBytes = 250)
        cache.record(0, 100)
        // A page whose decoded bytes alone exceed the budget is refused.
        val record = cache.record(1, 300)
        assertFalse(record.cached)
        assertTrue(record.evicted.isEmpty())
        assertEquals(setOf(0), cache.keys())
        assertEquals(100, cache.cachedCostBytes)
        // Fitting entries still cache next to the refused page.
        val fitting = cache.record(2, 150)
        assertTrue(fitting.cached)
        assertTrue(fitting.evicted.isEmpty())
        assertEquals(setOf(0, 2), cache.keys())
        assertEquals(250, cache.cachedCostBytes)
    }

    @Test
    fun reRecordingAPageReplacesItsCost() {
        val cache = CostLruCachePolicy(budgetBytes = 250)
        cache.record(0, 100)
        cache.record(1, 100)
        val grown = cache.record(0, 150)
        assertTrue(grown.cached)
        assertTrue(grown.evicted.isEmpty())
        assertEquals(250, cache.cachedCostBytes)
        assertEquals(setOf(0, 1), cache.keys())
        // Growing further evicts to make room, like a fresh record would.
        val overBudget = cache.record(0, 200)
        assertTrue(overBudget.cached)
        assertEquals(listOf(1), overBudget.evicted)
        assertEquals(200, cache.cachedCostBytes)
        assertEquals(setOf(0), cache.keys())
    }

    @Test
    fun removeFreesTheRecordedCost() {
        val cache = CostLruCachePolicy(budgetBytes = 250)
        cache.record(0, 100)
        cache.record(1, 100)
        assertTrue(cache.remove(1))
        assertFalse(cache.remove(99))
        assertEquals(100, cache.cachedCostBytes)
        // The freed budget admits another page without eviction.
        val record = cache.record(2, 100)
        assertTrue(record.cached)
        assertTrue(record.evicted.isEmpty())
        assertEquals(200, cache.cachedCostBytes)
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
        coordinator.onRenderCompleted(30, 100)
        coordinator.onRenderCompleted(31, 100)
        coordinator.onRenderCompleted(29, 100)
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
        coordinator.onRenderCompleted(32, 100)
        coordinator.onRenderCompleted(33, 100)
        coordinator.onRenderCompleted(34, 100)
        val jump = coordinator.onPageChanged(50, 61)
        // 34 stays: |34 - 50| = 16 is exactly at the keep radius.
        assertEquals(setOf(29, 30, 31, 32, 33), jump.evicted.toSet())
        assertEquals(listOf(50, 51, 49), jump.dispatched)
        assertEquals(50, jump.dispatched.first())
    }

    @Test
    fun coordinatorEvictsByCostUnderBudgetPressure() {
        val coordinator = RenderWindowCoordinator(cache = CostLruCachePolicy(budgetBytes = 250))
        coordinator.onPageChanged(30, 61)
        coordinator.onRenderCompleted(30, 100)
        coordinator.onRenderCompleted(31, 100)
        // Caching page 29 would exceed the budget: page 30 (LRU) is evicted.
        val completion = coordinator.onRenderCompleted(29, 100)
        assertTrue(completion.cached)
        assertEquals(listOf(30), completion.evicted)
        assertEquals(setOf(31, 29), coordinator.cachedPages())
    }

    @Test
    fun prefetchSkipsPagesThatAloneExceedTheBudget() {
        // Page 30 fits the budget; every other page would decode to 500 bytes.
        val coordinator = RenderWindowCoordinator(
            cache = CostLruCachePolicy(budgetBytes = 400),
            pageCostBytes = { if (it == 30) 100L else 500L },
        )
        val update = coordinator.onPageChanged(30, 61)
        // Only the center dispatches; the prefetch window renders on demand.
        assertEquals(listOf(30), update.dispatched)
        assertEquals(30, update.centerDispatched)
        assertTrue(coordinator.onRenderCompleted(30, 100).cached)
        // The skipped neighbors are never cached, so the next window change
        // still lists them as candidates and skips them again; nothing loops.
        val next = coordinator.onPageChanged(30, 61)
        assertTrue(next.dispatched.isEmpty())
        assertEquals(setOf(30), coordinator.cachedPages())
    }

    @Test
    fun oversizedCentersAreNotDispatchedAndRenderOnDemand() {
        val coordinator = RenderWindowCoordinator(
            cache = CostLruCachePolicy(budgetBytes = 400),
            pageCostBytes = { 500L },
        )
        val update = coordinator.onPageChanged(30, 61)
        assertNull(update.centerDispatched)
        assertTrue(update.dispatched.isEmpty())
        // Render-on-demand completion: the cache refuses the giant page.
        val completion = coordinator.onRenderCompleted(30, 500)
        assertFalse(completion.cached)
        assertTrue(coordinator.cachedPages().isEmpty())
    }

    @Test
    fun skippedOversizedPagesDoNotOccupyPrefetchSlots() {
        val coordinator = RenderWindowCoordinator(
            cache = CostLruCachePolicy(budgetBytes = 600),
            pageCostBytes = { if (it == 33) 700L else 100L },
        )
        coordinator.onPageChanged(30, 61)
        for (page in listOf(30, 31, 29, 32, 28, 33)) {
            coordinator.onRenderCompleted(page, if (page == 33) 700L else 100L)
        }
        // 33 refused the cache; the five fitting pages stay cached.
        assertEquals(setOf(30, 31, 29, 32, 28), coordinator.cachedPages())
        // The window needs only 33 (oversized) and 27 now: 33 is skipped and
        // 27 takes the slot instead of stalling behind the giant page.
        val update = coordinator.onPageChanged(30, 61)
        assertEquals(listOf(27), update.dispatched)
    }

    @Test
    fun invalidateDropsCacheAndFlightBookkeeping() {
        val coordinator = RenderWindowCoordinator()
        coordinator.onPageChanged(10, 61)
        coordinator.onRenderCompleted(10, 100)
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
