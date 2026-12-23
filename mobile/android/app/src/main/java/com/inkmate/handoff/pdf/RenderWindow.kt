package com.inkmate.handoff.pdf

/**
 * Pure scheduling kernel for lazy PDF page rendering, ported from the
 * desktop large-textbook optimization (commit 756f8aa):
 *
 * - `ensurePdfPageWindow` requests the current page plus a neighborhood of
 *   [RenderWindowPlanner.prefetchRadius] pages in each direction, marking
 *   offsets <= 1 as high priority, and clears stored page images farther
 *   than [RenderWindowPlanner.keepRadius] pages from the center;
 * - `PdfRenderSession::requestPage` deduplicates in-flight and queued pages,
 *   prepending high-priority requests;
 * - a cost-bounded LRU cache keeps the decoded page images under
 *   [CostLruCachePolicy.budgetBytes] (desktop: `pdfPageCache` is a `QCache`
 *   with `setMaxCost(96 * 1024)` KiB of decoded bitmap bytes), evicting the
 *   least recently used pages until the accumulated cost fits, and never
 *   caching a page whose bitmap alone exceeds the budget — the desktop
 *   re-decodes such pages on every paint, so they render on demand.
 *
 * On Android the window kernel is shared with a `PdfRenderer` wrapper that
 * opens one page handle per render and closes it immediately afterwards.
 * Everything here is framework-free and covered by JVM unit tests.
 */

data class RenderRequest(
    val pageIndex: Int,
    /** Requests with `offset <= 1` from the center jump the queue. */
    val highPriority: Boolean,
)

/**
 * Computes which pages to request and evict for a given reading position.
 */
class RenderWindowPlanner(
    /** Prefetched pages on each side of the center (desktop radius 3). */
    val prefetchRadius: Int = DEFAULT_PREFETCH_RADIUS,
    /** Pages kept around the center (desktop keepRadius 16). */
    val keepRadius: Int = DEFAULT_KEEP_RADIUS,
) {
    init {
        require(prefetchRadius >= 0) { "prefetchRadius must be non-negative" }
        require(keepRadius >= prefetchRadius) { "keepRadius must cover the prefetch window" }
    }

    data class Plan(
        val requests: List<RenderRequest>,
        /** Cached page indices that fell out of the keep window. */
        val evictions: List<Int>,
    )

    fun plan(center: Int, pageCount: Int, cached: Set<Int>, inFlight: Set<Int>): Plan {
        if (pageCount <= 0 || center < 0 || center >= pageCount) {
            return Plan(emptyList(), emptyList())
        }
        val requests = ArrayList<RenderRequest>()
        for (offset in 0..prefetchRadius) {
            val probes = if (offset == 0) intArrayOf(center) else intArrayOf(center + offset, center - offset)
            for (index in probes) {
                if (index < 0 || index >= pageCount) continue
                if (index in cached || index in inFlight) continue
                requests.add(RenderRequest(index, highPriority = offset <= 1))
            }
        }
        val evictions = cached.asSequence()
            .filter { it in 0 until pageCount }
            .filter { kotlin.math.abs(it - center) > keepRadius }
            .sorted()
            .toList()
        return Plan(requests, evictions)
    }

    companion object {
        const val DEFAULT_PREFETCH_RADIUS = 3
        const val DEFAULT_KEEP_RADIUS = 16
    }
}

/**
 * Bounds concurrent renders (the assignment's "at most 3 async prefetch
 * ahead") and orders the queue so high-priority requests render first,
 * mirroring `PdfRenderSession` queue handling.
 */
class PrefetchScheduler(private val maxInFlight: Int = DEFAULT_MAX_IN_FLIGHT) {
    init {
        require(maxInFlight >= 1) { "maxInFlight must be at least 1" }
    }

    private val inFlight = LinkedHashSet<Int>()

    val inFlightCount: Int get() = inFlight.size

    fun inFlightPages(): Set<Int> = inFlight.toSet()

    /**
     * Dispatches as many of [requests] as free slots allow. Duplicates of
     * pages already in flight are skipped; high-priority requests go first.
     * Returns the newly dispatched pages in dispatch order.
     */
    fun dispatch(requests: List<RenderRequest>): List<Int> {
        val ordered = requests.sortedByDescending { it.highPriority }
        val dispatched = ArrayList<Int>()
        for (request in ordered) {
            if (inFlight.size >= maxInFlight) break
            if (!inFlight.add(request.pageIndex)) continue
            dispatched.add(request.pageIndex)
        }
        return dispatched
    }

    /** Frees a slot and allows a later retry on failure. */
    fun complete(pageIndex: Int) {
        inFlight.remove(pageIndex)
    }

    fun isQueued(pageIndex: Int): Boolean = pageIndex in inFlight

    companion object {
        const val DEFAULT_MAX_IN_FLIGHT = 3
    }
}

/**
 * Cost-bounded LRU order for the bitmap cache, mirroring the desktop
 * `QCache` (`pdfPageCache`, `setMaxCost(96 * 1024)` KiB): every entry carries
 * the decoded bytes it occupies (width x height x 4 for ARGB_8888), and
 * recording a page evicts least-recently-used entries until the accumulated
 * cost fits the budget. A page whose decoded bitmap alone exceeds the budget
 * is never cached — the desktop re-decodes such pages on every paint, so
 * oversized pages render on demand instead.
 */
class CostLruCachePolicy(val budgetBytes: Long = DEFAULT_BUDGET_BYTES) {
    companion object {
        /** Desktop budget: `QCache::setMaxCost(96 * 1024)` KiB of decoded bytes. */
        const val DEFAULT_BUDGET_BYTES = 96L * 1024 * 1024
    }

    init {
        require(budgetBytes >= 1) { "budgetBytes must be positive" }
    }

    private val order = LinkedHashSet<Int>()
    private val costs = HashMap<Int, Long>()

    private var totalCostBytes = 0L

    /** Accumulated decoded bytes of every cached page. */
    val cachedCostBytes: Long get() = totalCostBytes

    val size: Int get() = order.size

    fun keys(): Set<Int> = order.toSet()

    fun contains(pageIndex: Int): Boolean = pageIndex in order

    /**
     * Records [pageIndex] as most recently used with a decoded-byte cost of
     * [costBytes], evicting least-recently-used entries until the total cost
     * fits the budget. A page whose cost alone exceeds the budget is not
     * cached; [CacheWriteResult.cached] reports that so callers drop the
     * bitmap.
     */
    fun record(pageIndex: Int, costBytes: Long): CacheWriteResult {
        require(costBytes >= 1) { "costBytes must be positive" }
        if (costBytes > budgetBytes) {
            return CacheWriteResult(cached = false, evicted = emptyList())
        }
        // Re-recording a cached page replaces its cost before evicting.
        costs.remove(pageIndex)?.let { totalCostBytes -= it }
        order.remove(pageIndex)
        val evicted = ArrayList<Int>()
        while (totalCostBytes + costBytes > budgetBytes && order.isNotEmpty()) {
            val oldest = order.first()
            totalCostBytes -= costs.remove(oldest) ?: 0L
            order.remove(oldest)
            evicted.add(oldest)
        }
        order.add(pageIndex)
        costs[pageIndex] = costBytes
        totalCostBytes += costBytes
        return CacheWriteResult(cached = true, evicted = evicted)
    }

    /** Marks a cached entry as most recently used. */
    fun touch(pageIndex: Int) {
        if (order.remove(pageIndex)) order.add(pageIndex)
    }

    fun remove(pageIndex: Int): Boolean {
        costs.remove(pageIndex)?.let { totalCostBytes -= it }
        return order.remove(pageIndex)
    }
}

/** Result of recording a rendered page into the cost-bounded cache. */
data class CacheWriteResult(
    /** Whether the page itself is cached; false when alone over budget. */
    val cached: Boolean,
    /** Pages evicted to make room, in eviction order. */
    val evicted: List<Int>,
)

/**
 * Composes planner, scheduler and cache policy into the single entry point
 * the renderer uses; all transitions are explicit so unit tests can drive a
 * fake page source through the same calls.
 */
class RenderWindowCoordinator(
    private val planner: RenderWindowPlanner = RenderWindowPlanner(),
    private val scheduler: PrefetchScheduler = PrefetchScheduler(),
    private val cache: CostLruCachePolicy = CostLruCachePolicy(),
    /**
     * Expected decoded bitmap bytes per page, or null when unknown. Pages
     * whose expected cost alone exceeds the cache budget skip dispatch and
     * render on demand (desktop cache degrade).
     */
    private val pageCostBytes: ((Int) -> Long?)? = null,
) {
    /** Effect of one reading-position change. */
    data class WindowUpdate(
        /**
         * The center page if it had to be dispatched now, else null (null
         * also when the center renders on demand because it alone exceeds
         * the cache budget).
         */
        val centerDispatched: Int?,
        /** Pages dispatched this update, in dispatch order (center first). */
        val dispatched: List<Int>,
        /** Cache keys evicted by this update; the renderer drops bitmaps. */
        val evicted: List<Int>,
    )

    fun onPageChanged(center: Int, pageCount: Int): WindowUpdate {
        val plan = planner.plan(center, pageCount, cache.keys(), scheduler.inFlightPages())
        val evicted = ArrayList<Int>()
        for (pageIndex in plan.evictions) {
            if (cache.remove(pageIndex)) evicted.add(pageIndex)
        }
        val dispatched = scheduler.dispatch(plan.requests.filterNot { exceedsBudget(it.pageIndex) })
        return WindowUpdate(
            centerDispatched = dispatched.firstOrNull { it == center },
            dispatched = dispatched,
            evicted = evicted,
        )
    }

    /** A page finished rendering; frees its slot, then caches it by cost. */
    fun onRenderCompleted(pageIndex: Int, costBytes: Long): CacheWriteResult {
        scheduler.complete(pageIndex)
        return cache.record(pageIndex, costBytes)
    }

    /** A render failed; the slot frees so the next window change retries. */
    fun onRenderFailed(pageIndex: Int) {
        scheduler.complete(pageIndex)
    }

    /** Explicit drop (e.g. document closed or bitmap replaced). */
    fun invalidate(pageIndex: Int) {
        cache.remove(pageIndex)
        scheduler.complete(pageIndex)
    }

    fun cachedPages(): Set<Int> = cache.keys()

    /** True when [pageIndex]'s expected bitmap alone exceeds the budget. */
    private fun exceedsBudget(pageIndex: Int): Boolean {
        val cost = pageCostBytes?.invoke(pageIndex) ?: return false
        return cost > cache.budgetBytes
    }
}
