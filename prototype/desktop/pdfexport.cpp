#include "pdfexport.h"

#include "pdfdocument.h"

#include <QMarginsF>
#include <QCryptographicHash>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <cmath>

bool PdfExport::write(const Notebook &notebook, const QString &path, QString *error) {
    auto fail = [&](const QString &message) { if (error) *error = message; return false; };
    if (path.isEmpty() || notebook.pages.isEmpty()) return fail("Notebook or output path is empty");
    QList<PdfRenderedPage> sourcePages;
    QString sourceDigest;
    if (!notebook.embeddedPdf.isEmpty()) {
        QString renderError;
        const auto rendered = PdfDocument::render(notebook.embeddedPdf, &renderError);
        if (!rendered) return fail(renderError);
        sourceDigest = QString::fromLatin1(QCryptographicHash::hash(notebook.embeddedPdf,
            QCryptographicHash::Sha256).toHex());
        sourcePages = *rendered;
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return fail(file.errorString());
    {
        QPdfWriter writer(&file);
        writer.setResolution(300);
        writer.setTitle(notebook.title);
        writer.setCreator("InkMate");
        QPainter painter;
        for (qsizetype i = 0; i < notebook.pages.size(); ++i) {
            const auto &page = notebook.pages[i];
            if (page.sourcePdfPage >= sourcePages.size())
                return fail("Notebook page refers to a missing source PDF page");
            const QSizeF millimeters = page.sourcePdfPage >= 0
                ? sourcePages[page.sourcePdfPage].sizeMillimeters : page.millimeters;
            if (!std::isfinite(millimeters.width()) || !std::isfinite(millimeters.height()) ||
                millimeters.width() <= 0 || millimeters.height() <= 0)
                return fail("Notebook page has invalid dimensions");
            const QPageSize size(millimeters, QPageSize::Millimeter,
                                 QString("InkMate-%1").arg(i), QPageSize::ExactMatch);
            const QPageLayout layout(size, QPageLayout::Portrait, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
            if (!writer.setPageLayout(layout)) return fail("Could not set PDF page dimensions");
            if (i > 0 && !writer.newPage()) return fail("Could not create a PDF page");
            if (i == 0 && !painter.begin(&writer)) return fail("Could not initialize PDF output");

            NotebookPage renderPage = page;
            if (renderPage.sourcePdfPage >= 0) {
                renderPage.sourcePagePng = sourcePages[renderPage.sourcePdfPage].png;
                renderPage.sourcePageCacheKey = sourceDigest + ":" + QString::number(renderPage.sourcePdfPage);
            }

            Paper paper;
            paper.pageMillimeters = millimeters;
            paper.paperStyle = page.paper;
            paper.gridSpacing = page.gridSpacing;
            paper.ruledSpacing = page.ruledSpacing;
            paper.ruledWidth = page.ruledWidth;
            paper.ruledLength = page.ruledLength;
            paper.sourcePagePng = renderPage.sourcePagePng;
            paper.sourcePageCacheKey = renderPage.sourcePageCacheKey;
            paper.setStrokes(page.strokes);
            const QRect target = writer.pageLayout().paintRectPixels(writer.resolution());
            if (target.isEmpty()) return fail("PDF page has no printable area");
            paper.paintForExport(painter, target);
        }
        if (painter.isActive()) painter.end();
    } // QPdfWriter writes its final cross-reference before QSaveFile is committed.
    if (!file.commit()) return fail(file.errorString());
    return true;
}
