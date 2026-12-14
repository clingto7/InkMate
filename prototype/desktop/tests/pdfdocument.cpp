#include "../pdfdocument.h"
#include "../paper.h"
#include "../pdfexport.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

static QByteArray mixedPdf() {
    QList<QByteArray> objects;
    objects << "<< /Type /Catalog /Pages 2 0 R >>"
            << "<< /Type /Pages /Kids [3 0 R 5 0 R 7 0 R 9 0 R] /Count 4 >>";
    const QList<QByteArray> boxes = {
        "[0 0 595 842]", "[0 0 842 595]", "[0 0 612 792]", "[0 0 420 595]"
    };
    for (int i = 0; i < boxes.size(); ++i) {
        const int pageObject = 3 + i * 2;
        const int contentsObject = pageObject + 1;
        const QByteArray rotation = i == 2 ? " /Rotate 90" : "";
        const QByteArray crop = i == 3 ? " /CropBox [12 18 408 577]" : "";
        objects << "<< /Type /Page /Parent 2 0 R /MediaBox " + boxes[i] + crop + rotation +
                       " /Resources << >> /Contents " + QByteArray::number(contentsObject) + " 0 R >>";
        const QByteArray content = "0.1 0.3 0.25 rg 24 24 120 90 re f\n";
        objects << "<< /Length " + QByteArray::number(content.size()) + " >>\nstream\n" + content + "endstream";
    }

    QByteArray pdf = "%PDF-1.4\n";
    QList<qint64> offsets{0};
    for (int i = 0; i < objects.size(); ++i) {
        offsets.append(pdf.size());
        pdf += QByteArray::number(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const qint64 xref = pdf.size();
    pdf += "xref\n0 " + QByteArray::number(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (int i = 1; i < offsets.size(); ++i)
        pdf += QByteArray::number(offsets[i]).rightJustified(10, '0') + " 00000 n \n";
    pdf += "trailer\n<< /Size " + QByteArray::number(objects.size() + 1) +
           " /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
    return pdf;
}

class PdfDocumentRegression : public QObject {
    Q_OBJECT
private slots:
    void orderedTextExtraction() {
        QByteArray pdf = mixedPdf();
        const auto path = qEnvironmentVariable("INKMATE_EST3306_PDF");
        if (!path.isEmpty()) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            pdf = file.readAll();
        }
        QJsonArray baseline;
        for (int pass=0; pass<2; ++pass) {
            bool finished = false;
            QJsonArray pages;
            QString error;
            QObject owner;
            PdfDocument::extractText(&owner, pdf, [&](QJsonArray result, QString failure){
                error = failure;
                pages = result;
                finished = true;
            });
            QVERIFY(!finished);
            QTRY_VERIFY_WITH_TIMEOUT(finished, 30000);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(pages.size(), path.isEmpty() ? 4 : 61);
            for (int i=0; i<pages.size(); ++i) {
                const auto page = pages.at(i).toObject();
                QCOMPARE(page["pageIndex"].toInt(-1), i);
                QCOMPARE(page["text"].toString().trimmed().isEmpty(), path.isEmpty());
            }
            if (pass) QCOMPARE(pages, baseline);
            baseline = pages;
        }
        qInfo() << "Ordered pages:" << baseline.size() << "text digest:"
                << QCryptographicHash::hash(QJsonDocument(baseline).toJson(QJsonDocument::Compact),QCryptographicHash::Sha256).toHex();
    }

    void rendersActualPdfPagesAtTheirEffectiveSizes() {
        QByteArray pdf = mixedPdf();
        const QString fixture = qEnvironmentVariable("INKMATE_PDF_FIXTURE");
        if (!fixture.isEmpty()) {
            QFile file(fixture);
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.errorString()));
            pdf = file.readAll();
        }

        QString error;
        const auto pages = PdfDocument::render(pdf, &error);
        QVERIFY2(pages.has_value(), qPrintable(error));
        QCOMPARE(pages->size(), 4);
        const QList<QSizeF> expectedPoints = {{595, 842}, {842, 595}, {792, 612}, {396, 559}};
        for (int i = 0; i < pages->size(); ++i) {
            const auto &page = pages->at(i);
            QImage image;
            QVERIFY(image.loadFromData(page.png, "PNG"));
            QVERIFY(image.width() > 200 && image.height() > 200);
            QVERIFY(image.width() <= 2048 && image.height() <= 2048 && image.sizeInBytes() <= 16 * 1024 * 1024);
            const QSizeF expectedMm(expectedPoints[i].width() * 25.4 / 72.0,
                                    expectedPoints[i].height() * 25.4 / 72.0);
            QVERIFY(qAbs(page.sizeMillimeters.width() - expectedMm.width()) < .02);
            QVERIFY(qAbs(page.sizeMillimeters.height() - expectedMm.height()) < .02);
            QVERIFY(qAbs(qreal(image.width()) / image.height() -
                         page.sizeMillimeters.width() / page.sizeMillimeters.height()) < .01);
            bool containsRenderedContent = false;
            for (int y = 0; y < image.height() && !containsRenderedContent; y += qMax(1, image.height() / 64))
                for (int x = 0; x < image.width(); x += qMax(1, image.width() / 64))
                    if (image.pixelColor(x, y) != QColor(Qt::white)) { containsRenderedContent = true; break; }
            QVERIFY(containsRenderedContent);
        }
    }

    void notebookSerializationEmbedsPdfAndStablePageSources() {
        const QByteArray pdf = mixedPdf();
        Notebook notebook = Notebook::create();
        notebook.title = "Mixed lecture";
        notebook.embeddedPdf = pdf;
        notebook.pages.clear();
        for (int source = 0; source < 4; ++source) {
            NotebookPage page;
            page.id = QString("page-%1").arg(source);
            page.sourcePdfPage = source;
            page.millimeters = {qreal(100 + source), qreal(200 + source)};
            if (source == 2)
                page.strokes.append({1, Tool::Pen, {{{.31, .68}, 42, .7, {3, -2}, Qt::LeftButton}}});
            notebook.pages.append(page);
        }

        const auto encoded = notebook.toJson();
        QCOMPARE(encoded.value("version").toInt(), 3);
        QCOMPARE(encoded.value("sourcePdfSha256").toString().toLatin1(),
                 QCryptographicHash::hash(pdf, QCryptographicHash::Sha256).toHex());
        const auto loaded = Notebook::fromJson(encoded);
        QVERIFY(loaded.has_value());
        QCOMPARE(loaded->embeddedPdf, pdf);
        QCOMPARE(loaded->pages.size(), 4);
        for (int source = 0; source < 4; ++source)
            QCOMPARE(loaded->pages[source].sourcePdfPage, source);
        QCOMPARE(loaded->pages[2].strokes.first().samples.first().page, QPointF(.31, .68));

        auto legacy = Notebook::create().toJson();
        legacy.insert("version", 1);
        legacy.remove("sourcePdfBase64");
        legacy.remove("sourcePdfSha256");
        auto legacyPages = legacy.value("pages").toArray();
        auto legacyPage = legacyPages.first().toObject();
        legacyPage.remove("sourcePdfPage");
        legacyPages[0] = legacyPage;
        legacy.insert("pages", legacyPages);
        const auto legacyNotebook = Notebook::fromJson(legacy);
        QVERIFY(legacyNotebook.has_value());
        QVERIFY(legacyNotebook->embeddedPdf.isEmpty());
        QCOMPARE(legacyNotebook->pages.first().sourcePdfPage, -1);

        auto tampered = encoded;
        tampered.insert("sourcePdfSha256", QString(64, '0'));
        QVERIFY(!Notebook::fromJson(tampered));
    }

    void exportsCurrentNotebookOrderWithMixedGeometryAndVisibleInk() {
        Notebook notebook = Notebook::create();
        notebook.embeddedPdf = mixedPdf();
        notebook.pages.clear();
        const QList<QSizeF> sizes = {{210, 297}, {297, 210}, {215.9, 279.4}};
        for (int i = 0; i < sizes.size(); ++i) {
            NotebookPage page;
            page.id = QString("export-%1").arg(i);
            page.millimeters = sizes[i];
            page.sourcePdfPage = i == 0 ? 0 : (i == 2 ? 2 : -1);
            if (i == 1) { // custom geometry on an inserted page
                page.sourcePdfPage = -1;
                page.paper = "grid";
            }
            if (i == 2) {
                BrushAppearance brush; brush.color = QColor("#d02040"); brush.width = 16; brush.pressureSensitive = true;
                page.strokes.append({1, Tool::Pen, {{{.2,.5},1,.1,{},{}},{{.8,.5},2,.95,{},{}}}, brush});
            }
            notebook.pages.append(page);
        }
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString output = directory.filePath("annotated.pdf");
        QString error;
        QVERIFY2(PdfExport::write(notebook, output, &error), qPrintable(error));
        QFile pdfFile(output);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        const QByteArray outputPdf = pdfFile.readAll();
        QVERIFY(outputPdf.startsWith("%PDF-"));
        QString parseError;
        const auto outputPages = PdfDocument::render(outputPdf, &parseError);
        QVERIFY2(outputPages && outputPages->size() == 3, qPrintable(parseError));
        // Legacy source dimensions are corrected from the rotated/cropped PDF.
        const QList<QSizeF> exportedSizes = {{595 * 25.4 / 72, 842 * 25.4 / 72}, sizes[1], {279.4, 215.9}};
        for (int i = 0; i < sizes.size(); ++i) {
            QVERIFY(qAbs(outputPages->at(i).sizeMillimeters.width()-exportedSizes[i].width()) < .15);
            QVERIFY(qAbs(outputPages->at(i).sizeMillimeters.height()-exportedSizes[i].height()) < .15);
        }
        QCOMPARE(notebook.embeddedPdf, mixedPdf()); // export does not mutate the source model
        QImage rendered;
        QVERIFY(rendered.loadFromData(outputPages->at(2).png, "PNG"));
        QVERIFY(!rendered.isNull());
        bool redInk = false;
        for (int y = qRound(rendered.height()*.4); y < qRound(rendered.height()*.6) && !redInk; ++y)
            for (int x = qRound(rendered.width()*.15); x < qRound(rendered.width()*.85); ++x) {
                const QColor c = rendered.pixelColor(x, y);
                if (c.red() > c.green() * 1.4 && c.red() > c.blue() * 1.2) { redInk = true; break; }
            }
        QVERIFY(redInk);
    }

    void inspectAndLazyRenderSession() {
        const QByteArray pdf = mixedPdf();
        QString error;
        const auto infos = PdfDocument::inspect(pdf, &error);
        QVERIFY2(infos && infos->size() == 4, qPrintable(error));

        PdfRenderSession session;
        QList<PdfPageInfo> openedInfos;
        QVERIFY2(session.open(pdf, &openedInfos, &error), qPrintable(error));
        QCOMPARE(openedInfos.size(), 4);

        QHash<int, QByteArray> asyncResults;
        session.pageRendered = [&](int idx, QByteArray png) {
            asyncResults.insert(idx, std::move(png));
        };
        session.requestPage(2, true);
        QTRY_VERIFY_WITH_TIMEOUT(asyncResults.contains(2), 10000);
        QImage asyncImg;
        QVERIFY(asyncImg.loadFromData(asyncResults.value(2), "PNG"));

        const QByteArray syncPng = session.renderPageSync(0);
        QVERIFY(!syncPng.isEmpty());
        QImage syncImg;
        QVERIFY(syncImg.loadFromData(syncPng, "PNG"));
        session.close();
        QVERIFY(!session.isOpen());
    }
};

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    PdfDocumentRegression test;
    return QTest::qExec(&test, argc, argv);
}

#include "pdfdocument.moc"
