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
 * - a bounded LRU cache keeps at most [LruCachePolicy.capacity] page images.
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
 * Page-count bounded LRU order for the bitmap cache (desktop keeps decoded
 * pages near the reading position; Android bounds the set to 16 entries).
 */
class LruCachePolicy(private val capacity: Int = DEFAULT_CAPACITY) {
    init {
        require(capacity >= 1) { "capacity must be at least 1" }
    }

    companion object {
        const val DEFAULT_CAPACITY = 16
    }

    private val order = LinkedHashSet<Int>()

    val size: Int get() = order.size

    fun keys(): Set<Int> = order.toSet()

    fun contains(pageIndex: Int): Boolean = pageIndex in order

    /**
     * Records [pageIndex] as most recently used and evicts the least
     * recently used entries beyond capacity, returning their indices.
     */
    fun record(pageIndex: Int): List<Int> {
        order.remove(pageIndex)
        order.add(pageIndex)
        val evicted = ArrayList<Int>()
        while (order.size > capacity) {
            val oldest = order.first()
            order.remove(oldest)
            evicted.add(oldest)
        }
        return evicted
    }

    /** Marks a cached entry as most recently used. */
    fun touch(pageIndex: Int) {
        if (order.remove(pageIndex)) order.add(pageIndex)
    }

    fun remove(pageIndex: Int): Boolean = order.remove(pageIndex)
}

/**
 * Composes planner, scheduler and cache policy into the single entry point
 * the renderer uses; all transitions are explicit so unit tests can drive a
 * fake page source through the same calls.
 */
class RenderWindowCoordinator(
    private val planner: RenderWindowPlanner = RenderWindowPlanner(),
    private val scheduler: PrefetchScheduler = PrefetchScheduler(),
    private val cache: LruCachePolicy = LruCachePolicy(),
) {
    /** Effect of one reading-position change. */
    data class WindowUpdate(
        /** The center page if it had to be dispatched now, else null. */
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
        val dispatched = scheduler.dispatch(plan.requests)
        return WindowUpdate(
            centerDispatched = dispatched.firstOrNull { it == center },
            dispatched = dispatched,
            evicted = evicted,
        )
    }

    /** A page finished rendering; frees its slot, then caches it (LRU). */
    fun onRenderCompleted(pageIndex: Int): List<Int> {
        scheduler.complete(pageIndex)
        return cache.record(pageIndex)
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
}
