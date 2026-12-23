package com.inkmate.handoff.pdf

import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.pdf.PdfRenderer
import android.os.ParcelFileDescriptor
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelChildren
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException

/**
 * Lazy PDF page renderer for Android, mirroring the desktop large-textbook
 * pipeline (commit 756f8aa): a window of pages around the reading position
 * is rendered ahead (at most 3 renders outstanding), stored pages outside
 * the keep window are dropped, and the decoded-bitmap cache is bounded by
 * accumulated decoded bytes (desktop: a 96 MB `QCache`; pages that alone
 * exceed the budget render on demand instead of being cached). Page handles
 * follow the explicit `PdfRenderer` lifecycle: one page open per render,
 * closed immediately after the bitmap is produced.
 *
 * The window/cache/prefetch kernel lives in the framework-free
 * [RenderWindowCoordinator]; `PdfRenderer` itself sits behind [PageSource]
 * so instrumentation can stub it, and JVM tests cover the kernel only.
 */
class LazyPdfRenderer(
    pdfBytes: ByteArray,
    /** Coroutine scope for background renders; cancelled by [close]. */
    private val scope: kotlinx.coroutines.CoroutineScope,
    /** Writable directory for the temp copy the renderer reads from. */
    private val cacheDir: File,
    /** Requested device-pixel scale; capped by [RenderScaleMath]. */
    private val renderScale: Float = DEFAULT_RENDER_SCALE,
) : AutoCloseable {

    /**
     * Pluggable page source so tests and instrumentation can stub the
     * Android `PdfRenderer` (which cannot run on the JVM).
     */
    interface PageSource : AutoCloseable {
        val pageCount: Int

        fun pageGeometry(index: Int): PdfPageGeometry

        /** Renders one page at [scale]; implementations own page handles. */
        fun renderPage(index: Int, scale: Float): Bitmap
    }

    /** `android.graphics.pdf.PdfRenderer` wrapper with explicit handles. */
    class AndroidPdfPageSource(
        pdfBytes: ByteArray,
        cacheDir: File,
    ) : PageSource {
        private val file: File = File.createTempFile("inkmate-pdf-", ".pdf", cacheDir)
        private val descriptor: ParcelFileDescriptor
        private val renderer: PdfRenderer

        init {
            try {
                file.writeBytes(pdfBytes)
                descriptor = ParcelFileDescriptor.open(
                    file,
                    ParcelFileDescriptor.MODE_READ_ONLY,
                )
                renderer = PdfRenderer(descriptor)
            } catch (error: Exception) {
                file.delete()
                throw IOException("Could not open the PDF for rendering", error)
            }
        }

        override val pageCount: Int
            get() = renderer.pageCount

        override fun pageGeometry(index: Int): PdfPageGeometry {
            // A renderer may open only one page at a time; inspect and close.
            renderer.openPage(index).use { page ->
                return PdfPageGeometry(page.width.toDouble(), page.height.toDouble())
            }
        }

        override fun renderPage(index: Int, scale: Float): Bitmap {
            // Explicit page-handle lifecycle: open, render, close immediately.
            renderer.openPage(index).use { page ->
                val size = PdfPageGeometry(page.width.toDouble(), page.height.toDouble())
                    .pixelSize(scale)
                val bitmap = Bitmap.createBitmap(size.width, size.height, Bitmap.Config.ARGB_8888)
                bitmap.eraseColor(Color.WHITE)
                page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY)
                return bitmap
            }
        }

        override fun close() {
            renderer.close()
            descriptor.close()
            file.delete()
        }
    }

    val pageCount: Int
        get() = source.pageCount

    /** Called on a background thread whenever a page bitmap is ready. */
    var onPageReady: ((pageIndex: Int, bitmap: Bitmap) -> Unit)? = null

    private val source: PageSource = AndroidPdfPageSource(pdfBytes, cacheDir)
    private val coordinator = RenderWindowCoordinator(pageCostBytes = ::expectedPageCostBytes)
    private val mutex = Mutex()
    private val bitmaps = HashMap<Int, Bitmap>()

    /** Memoized expected decoded bytes per page for the oversize skip. */
    private val expectedCosts = HashMap<Int, Long>()

    private val jobs = ArrayList<Job>()

    @Volatile
    private var closed = false

    /** Physical page size in millimeters (1-based UI values stay upstream). */
    fun pageMillimeters(index: Int): Pair<Double, Double> {
        val geometry = source.pageGeometry(index)
        return geometry.widthMillimeters to geometry.heightMillimeters
    }

    /**
     * Updates the render window for a new reading position: drops pages far
     * from the center and requests/prefetches the surrounding window.
     */
    fun onCenterPageChanged(centerIndex: Int) {
        if (closed) return
        val update = coordinator.onPageChanged(centerIndex, source.pageCount)
        synchronized(bitmaps) {
            for (pageIndex in update.evicted) bitmaps.remove(pageIndex)
        }
        for (pageIndex in update.dispatched) {
            jobs.add(scope.launch(Dispatchers.IO) { renderAndCache(pageIndex) })
        }
    }

    /** Returns the page bitmap, rendering synchronously when not cached. */
    suspend fun awaitPage(pageIndex: Int): Bitmap? {
        synchronized(bitmaps) { bitmaps[pageIndex] }?.let { return it }
        if (closed || pageIndex < 0 || pageIndex >= source.pageCount) return null
        return renderAndCache(pageIndex)
    }

    /**
     * Renders (or reuses) the page and crops a normalized lasso region with
     * the desktop 1.5% margin, compressed as JPEG (uploads) or PNG.
     */
    suspend fun cropRegion(
        pageIndex: Int,
        region: com.inkmate.handoff.model.AnnotationRegion,
        format: RegionImageFormat = RegionImageFormat.JPEG,
        quality: Int = DEFAULT_JPEG_QUALITY,
    ): ByteArray? {
        val page = awaitPage(pageIndex) ?: return null
        val crop = RegionCropMath.cropRect(region, page.width, page.height) ?: return null
        val cropped = Bitmap.createBitmap(page, crop.left, crop.top, crop.width, crop.height)
        val bytes = withContext(Dispatchers.IO) {
            ByteArrayOutputStream().use { output ->
                val compressFormat = when (format) {
                    RegionImageFormat.JPEG -> Bitmap.CompressFormat.JPEG
                    RegionImageFormat.PNG -> Bitmap.CompressFormat.PNG
                }
                cropped.compress(compressFormat, quality, output)
                output.toByteArray()
            }
        }
        if (cropped !== page) cropped.recycle()
        return bytes.takeIf { it.isNotEmpty() }
    }

    private suspend fun renderAndCache(pageIndex: Int): Bitmap? {
        val geometry = try {
            source.pageGeometry(pageIndex)
        } catch (_: Exception) {
            coordinator.onRenderFailed(pageIndex)
            return null
        }
        val scale = RenderScaleMath.cappedScale(renderScale, geometry)
        if (scale <= 0f) {
            coordinator.onRenderFailed(pageIndex)
            return null
        }
        val bitmap = try {
            mutex.withLock { source.renderPage(pageIndex, scale) }
        } catch (_: Exception) {
            coordinator.onRenderFailed(pageIndex)
            return null
        }
        val completion = coordinator.onRenderCompleted(pageIndex, bitmap.byteCount.toLong())
        synchronized(bitmaps) {
            if (completion.cached) {
                bitmaps[pageIndex] = bitmap
            } else {
                // A page that alone exceeds the cache budget renders on
                // demand; keep the bitmap map in step with the cache.
                bitmaps.remove(pageIndex)
            }
            for (evictedPage in completion.evicted) bitmaps.remove(evictedPage)
        }
        onPageReady?.invoke(pageIndex, bitmap)
        return bitmap
    }

    /**
     * Expected decoded bytes for one page (width x height x 4 for ARGB_8888,
     * the desktop `QCache` cost), or null when the geometry cannot be read
     * right now. The coordinator skips prefetching pages whose cost alone
     * exceeds the cache budget; failures return null so the page dispatches
     * normally and the actual bitmap cost decides caching at completion.
     */
    private fun expectedPageCostBytes(pageIndex: Int): Long? {
        synchronized(expectedCosts) { expectedCosts[pageIndex] }?.let { return it }
        val cost = try {
            val geometry = source.pageGeometry(pageIndex)
            val scale = RenderScaleMath.cappedScale(renderScale, geometry)
            if (scale <= 0f) return null
            val size = geometry.pixelSize(scale)
            size.width.toLong() * size.height * 4L
        } catch (_: Exception) {
            return null
        }
        synchronized(expectedCosts) { expectedCosts[pageIndex] = cost }
        return cost
    }

    override fun close() {
        if (closed) return
        closed = true
        synchronized(bitmaps) { bitmaps.clear() }
        jobs.forEach { it.cancel() }
        jobs.clear()
        scope.coroutineContext.cancelChildren()
        source.close()
    }

    companion object {
        /** Device-pixel render scale before the desktop caps apply. */
        const val DEFAULT_RENDER_SCALE = 2.0f

        const val DEFAULT_JPEG_QUALITY = 85
    }
}
