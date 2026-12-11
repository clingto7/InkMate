#define main prototype_entry
#include "../main.cpp"
#undef main

#include "../pdfdocument.h"
#include <QtTest>
#include <QSaveFile>
#include <QTemporaryDir>
#include <stdexcept>

static QByteArray sampleLecturePdf() {
    QList<QByteArray> objects;
    objects << "<< /Type /Catalog /Pages 2 0 R >>"
            << "<< /Type /Pages /Kids [3 0 R 5 0 R 7 0 R 9 0 R] /Count 4 >>";
    const QList<QByteArray> boxes = {"[0 0 595 842]", "[0 0 842 595]", "[0 0 612 792]", "[0 0 420 595]"};
    for (int i = 0; i < boxes.size(); ++i) {
        const int pageObject = 3 + i * 2;
        const int contentObject = pageObject + 1;
        const QByteArray rotation = i == 2 ? " /Rotate 90" : "";
        const QByteArray crop = i == 3 ? " /CropBox [12 18 408 577]" : "";
        objects << "<< /Type /Page /Parent 2 0 R /MediaBox " + boxes[i] + crop + rotation +
                       " /Resources << >> /Contents " + QByteArray::number(contentObject) + " 0 R >>";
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

static QAction *action(Desk &desk, const QString &label) {
    for (auto *candidate : desk.findChildren<QAction *>())
        if (candidate->text() == label) return candidate;
    return nullptr;
}

static bool chooseFileDialog(QWidget &owner, const QString &actionLabel, const QString &path,
                             QString *modalError = nullptr) {
    bool selected = false;
    if (modalError) modalError->clear();
    QElapsedTimer deadline;
    deadline.start();
    QTimer poll;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, &owner, [&] {
        auto *modal = QApplication::activeModalWidget();
        auto *file = qobject_cast<QFileDialog *>(modal);
        if (!file) {
            if (auto *message = qobject_cast<QMessageBox *>(modal)) {
                if (modalError) *modalError = message->text();
                if (auto *ok = message->button(QMessageBox::Ok)) ok->click();
                else static_cast<QDialog *>(message)->accept();
                return;
            }
            if (modal && deadline.elapsed() > 10000) {
                if (modalError) *modalError = "Unexpected modal dialog: " + modal->windowTitle();
                static_cast<QDialog *>(modal)->reject();
            }
            return;
        }
        file->setDirectory(QFileInfo(path).absolutePath());
        for (auto *edit : file->findChildren<QLineEdit *>()) edit->setText(path);
        file->selectFile(path);
        const auto chosen = file->selectedFiles();
        if (!chosen.isEmpty() && QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath()) ==
                                 QDir::cleanPath(QFileInfo(path).absoluteFilePath())) {
            selected = true;
            static_cast<QDialog *>(file)->accept();
        }
        if (!selected && deadline.elapsed() > 10000) {
            if (modalError) *modalError = "File picker did not accept the requested path";
            static_cast<QDialog *>(file)->reject();
        }
    });
    poll.start();
    auto *trigger = action(static_cast<Desk &>(owner), actionLabel);
    if (trigger) trigger->trigger();
    else if (modalError) *modalError = "Requested menu action is missing: " + actionLabel;
    poll.stop();
    return selected && (!modalError || modalError->isEmpty());
}

static void verify(bool test, const char *message) {
    if (!test) throw std::runtime_error(message);
    qInfo().noquote() << message;
}

static void verifyFileDialog(Desk &desk, const QString &actionLabel, const QString &path,
                             const QString &purpose) {
    QString error;
    const bool accepted = chooseFileDialog(desk, actionLabel, path, &error);
    const QByteArray message = (error.isEmpty() ? purpose : purpose + ": " + error).toUtf8();
    verify(accepted, message.constData());
}

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setOrganizationName("InkMate");
    app.setApplicationName("墨伴");
    QTemporaryDir temporary;
    verify(temporary.isValid(), "temporary acceptance directory is available");
    qputenv("INKMATE_RECOVERY_DIR", QDir(temporary.path()).filePath("recovery").toLocal8Bit());
    const QString sourcePath = temporary.filePath("fresh-original.pdf");
    const QString notebookPath = temporary.filePath("portable-lecture.inkmate");
    const QString notebookInput = qEnvironmentVariable("INKMATE_PDF_NOTEBOOK_IN");
    QByteArray source = sampleLecturePdf();
    const QString fixture = qEnvironmentVariable("INKMATE_PDF_FIXTURE");
    if (notebookInput.isEmpty() && !fixture.isEmpty()) {
        QFile input(fixture);
        verify(input.open(QIODevice::ReadOnly), "acceptance fixture can be read");
        source = input.readAll();
    }

    Desk desk;
    desk.show();
    app.processEvents();

    QString notebookPathForTest;
    if (!notebookInput.isEmpty()) {
        notebookPathForTest = temporary.filePath("transferred-candidate.inkmate");
        verify(QFile::copy(notebookInput, notebookPathForTest), "transferred notebook is copied into the isolated test directory");
        QFile input(notebookPathForTest);
        verify(input.open(QIODevice::ReadOnly), "cross-machine notebook file can be read");
        const auto imported = Notebook::fromJson(QJsonDocument::fromJson(input.readAll()).object());
        verify(imported && !imported->embeddedPdf.isEmpty(), "cross-machine notebook embeds the lecture PDF");
        source = imported->embeddedPdf;
        verifyFileDialog(desk, "打开笔记…", notebookPathForTest,
                         "normal UI opens the transferred notebook without its original PDF");
    } else {
        QFile sourceFile(sourcePath);
        verify(sourceFile.open(QIODevice::WriteOnly) && sourceFile.write(source) == source.size(),
               "fresh temporary original PDF is written");
        sourceFile.close();
        verifyFileDialog(desk, "导入 PDF 讲义…", sourcePath, "UI imports the PDF lecture");
        app.processEvents();

        Paper *rotated = nullptr;
        Paper *cropped = nullptr;
        for (auto *widget : desk.findChildren<QWidget *>())
            if (auto *page = dynamic_cast<Paper *>(widget)) {
                if (page->property("sourcePdfPage").toInt() == 2) rotated = page;
                if (page->property("sourcePdfPage").toInt() == 3) cropped = page;
            }
        verify(rotated && qAbs(rotated->pageMillimeters.width() - 279.4) < .02 &&
               qAbs(rotated->pageMillimeters.height() - 215.9) < .02,
               "rotated PDF page keeps its effective landscape size");
        verify(cropped && qAbs(cropped->pageMillimeters.width() - 139.7) < .02 &&
               qAbs(cropped->pageMillimeters.height() - 197.202) < .03,
               "cropped PDF page keeps the crop box dimensions");
        verifyFileDialog(desk, "保存笔记…", notebookPath, "the single-file PDF notebook is saved");
        notebookPathForTest = notebookPath;
        verify(QFile::remove(sourcePath), "fresh temporary original is removed");
        verifyFileDialog(desk, "打开笔记…", notebookPathForTest,
                         "notebook reopens without the original PDF");
        app.processEvents();
    }

    QFile portableFile(notebookPathForTest);
    verify(portableFile.open(QIODevice::ReadOnly), "saved portable notebook can be read");
    const QByteArray portableBytes = portableFile.readAll();
    portableFile.close();
    auto expected = Notebook::fromJson(QJsonDocument::fromJson(portableBytes).object());
    verify(expected && expected->embeddedPdf == source && expected->pages.size() == 4,
           "notebook contains the exact original PDF bytes and page-source mappings");

    QList<Paper *> pages;
    for (const auto &expectedPage : expected->pages) {
        Paper *canvas = nullptr;
        for (auto *widget : desk.findChildren<QWidget *>())
            if (auto *page = dynamic_cast<Paper *>(widget); page &&
                page->property("pageId").toString() == expectedPage.id) canvas = page;
        verify(canvas && canvas->property("sourcePdfPage").toInt() == expectedPage.sourcePdfPage,
               "each notebook page retains its ordered PDF source index");
        verify(canvas && !canvas->sourcePagePng.isEmpty(), "each source page has a compressed real PDF render");
        verify(canvas && canvas->strokes.size() == expectedPage.strokes.size(),
               "every annotated page matches its serialized page-local ink");
        if (canvas) {
            for (int strokeIndex = 0; strokeIndex < expectedPage.strokes.size(); ++strokeIndex) {
                const auto &actualStroke = canvas->strokes[strokeIndex];
                const auto &savedStroke = expectedPage.strokes[strokeIndex];
                verify(actualStroke.id == savedStroke.id && actualStroke.samples.size() == savedStroke.samples.size(),
                       "each mapped page retains its original stroke identity and sample count");
                for (int sampleIndex = 0; sampleIndex < savedStroke.samples.size(); ++sampleIndex)
                    verify(actualStroke.samples[sampleIndex].page == savedStroke.samples[sampleIndex].page,
                           "each mapped page retains its normalized sample coordinates");
            }
            QImage base;
            verify(base.loadFromData(canvas->sourcePagePng, "PNG"), "source page render decodes on the destination");
            verify(qAbs(qreal(base.width()) / base.height() -
                        canvas->pageMillimeters.width() / canvas->pageMillimeters.height()) < .01,
                   "rendered PDF base and writable page share the same aspect and normalized coordinate frame");
            pages.append(canvas);
        }
    }
    verify(pages.size() == expected->pages.size(), "all lecture pages are present after open");

    Paper *navigationPage = pages.first();
    const QSize beforeZoomSize = navigationPage->size();
    const QByteArray beforeZoomBase = navigationPage->sourcePagePng;
    const QString beforeZoomPageId = navigationPage->property("pageId").toString();
    const QPoint zoomPoint = navigationPage->rect().center();
    const QPoint zoomGlobal = navigationPage->mapToGlobal(zoomPoint);
    QWheelEvent pdfZoom(QPointF(zoomPoint), QPointF(zoomGlobal), {}, {0, 120}, Qt::NoButton,
                        Qt::ControlModifier, Qt::ScrollUpdate, false);
    QApplication::sendEvent(navigationPage, &pdfZoom);
    app.processEvents();
    verify(pdfZoom.isAccepted() && navigationPage->size() != beforeZoomSize,
           "zoom navigation changes the displayed size of an embedded PDF page");
    auto *fitPage = desk.findChild<QAction *>("fitPage");
    verify(fitPage, "embedded PDF notebook exposes the fit-page navigation action");
    fitPage->trigger();
    app.processEvents();
    verify(navigationPage->property("pageId").toString() == beforeZoomPageId &&
           navigationPage->sourcePagePng == beforeZoomBase &&
           navigationPage->property("sourcePdfPage").toInt() == expected->pages.first().sourcePdfPage,
           "fit-page navigation keeps the embedded PDF background and source mapping attached");
    if (!expected->pages.first().strokes.isEmpty())
        verify(navigationPage->strokes.first().samples.first().page ==
               expected->pages.first().strokes.first().samples.first().page,
               "zoom and fit navigation preserve normalized PDF page ink");

    auto rejectImportWithoutReplacing = [&](const QString &path, const QString &caseName) {
        QString error;
        const bool accepted = chooseFileDialog(desk, "导入 PDF 讲义…", path, &error);
        verify(!accepted && !error.isEmpty(), (caseName + " is rejected with a visible import error").toUtf8().constData());
        QList<Paper *> after;
        for (const auto &expectedPage : expected->pages) {
            Paper *canvas = nullptr;
            for (auto *widget : desk.findChildren<QWidget *>())
                if (auto *page = dynamic_cast<Paper *>(widget); page &&
                    page->property("pageId").toString() == expectedPage.id) canvas = page;
            verify(canvas && canvas->strokes.size() == expectedPage.strokes.size() &&
                   canvas->property("sourcePdfPage").toInt() == expectedPage.sourcePdfPage,
                   (caseName + " leaves the open notebook pages and ink unchanged").toUtf8().constData());
            after.append(canvas);
        }
        verify(after.size() == pages.size(), (caseName + " leaves the current document open").toUtf8().constData());
    };
    const QString emptyPdfPath = temporary.filePath("empty.pdf");
    QFile emptyPdf(emptyPdfPath);
    verify(emptyPdf.open(QIODevice::WriteOnly), "empty PDF test file can be created");
    emptyPdf.close();
    rejectImportWithoutReplacing(emptyPdfPath, "empty PDF import");
    const QString malformedPdfPath = temporary.filePath("malformed.pdf");
    QFile malformedPdf(malformedPdfPath);
    const QByteArray malformedBytes("%PDF-invalid\n");
    verify(malformedPdf.open(QIODevice::WriteOnly) && malformedPdf.write(malformedBytes) == malformedBytes.size(),
           "malformed PDF test file can be created");
    malformedPdf.close();
    rejectImportWithoutReplacing(malformedPdfPath, "malformed PDF import");

    if (qEnvironmentVariableIsSet("INKMATE_PDF_VERIFY_RECOVERY")) {
        QTemporaryDir recoveryDirectory;
        verify(recoveryDirectory.isValid(), "isolated PDF recovery directory is available");
        RecoveryStore store(recoveryDirectory.path());
        const QString checkpointPath = store.checkpointPath(expected->id, "pdf-acceptance");
        auto lock = store.acquire(checkpointPath);
        verify(lock != nullptr, "PDF recovery checkpoint lock is acquired");
        QString error;
        verify(store.write(checkpointPath, *expected, *lock, notebookPathForTest, &error),
               "PDF-backed notes are written to the crash-recovery envelope");
        Notebook recovered;
        QString recoveredPath;
        verify(store.read(checkpointPath, &recovered, &recoveredPath, &error) &&
               recovered.embeddedPdf == source && recovered.pages.size() == expected->pages.size(),
               "recovery restores the embedded PDF and page-source mappings");
        const auto rendered = PdfDocument::render(recovered.embeddedPdf, &error);
        verify(rendered && rendered->size() == recovered.pages.size(),
               "recovery loader can render all PDF pages from embedded bytes");
        for (int i = 0; i < recovered.pages.size(); ++i) {
            auto &page = recovered.pages[i];
            page.sourcePagePng = (*rendered)[page.sourcePdfPage].png;
            QImage base;
            verify(base.loadFromData(page.sourcePagePng, "PNG") &&
                   qAbs(qreal(base.width()) / base.height() -
                        page.millimeters.width() / page.millimeters.height()) < .01,
                   "recovered PDF page base matches its saved physical page size");
        }
    }

    Paper *editedPage = nullptr;
    for (auto *page : pages) if (!page->strokes.isEmpty()) { editedPage = page; break; }
    if (!editedPage) {
        for (auto *page : pages) if (page->property("sourcePdfPage").toInt() == 2) editedPage = page;
        verify(editedPage, "the rotated source page is available for annotation");
        editedPage->brushAppearance = BrushAppearance{QColor("#d02070"), 5.5, false};
        editedPage->setFocus();
        const QRectF area = editedPage->inkArea();
        const QPoint start(qRound(area.left() + .31 * area.width()), qRound(area.top() + .68 * area.height()));
        const QPoint end(qRound(area.left() + .36 * area.width()), qRound(area.top() + .71 * area.height()));
        QTest::mousePress(editedPage, Qt::LeftButton, {}, start);
        QTest::mouseMove(editedPage, end);
        QTest::mouseRelease(editedPage, Qt::LeftButton, {}, end);
        app.processEvents();
        const QPointF first = editedPage->strokes.first().samples.first().page;
        verify(editedPage->strokes.size() == 1 && qAbs(first.x() - .31) < .01 && qAbs(first.y() - .68) < .01,
               "reopened PDF page accepts normalized editable ink within pointer rounding tolerance");
    } else {
        editedPage->brushAppearance = BrushAppearance{QColor("#d02070"), 5.5, false};
        const auto originalStrokes = editedPage->strokes;
        const auto firstSample = originalStrokes.first().samples.first().page;
        QAction *eraser = nullptr;
        QAction *undo = nullptr;
        for (auto *candidate : desk.findChildren<QAction *>()) {
            if (candidate->text() == "整笔擦") eraser = candidate;
            if (candidate->text() == "撤销") undo = candidate;
        }
        verify(eraser && undo, "the transferred notebook uses existing eraser and undo entry points");
        eraser->trigger();
        const auto area = editedPage->inkArea();
        const QPoint hit(qRound(area.left() + firstSample.x() * area.width()),
                         qRound(area.top() + firstSample.y() * area.height()));
        QTest::mousePress(editedPage, Qt::LeftButton, {}, hit);
        QTest::mouseRelease(editedPage, Qt::LeftButton, {}, hit);
        app.processEvents();
        verify(editedPage->strokes.size() + 1 == originalStrokes.size(),
               "destination eraser removes a transferred stroke");
        undo->trigger();
        verify(editedPage->strokes.size() == originalStrokes.size() &&
               editedPage->strokes.first().samples.first().page == firstSample,
               "destination undo restores the exact normalized stroke");
        QAction *pen = nullptr;
        for (auto *candidate : desk.findChildren<QAction *>()) if (candidate->text() == "钢笔") pen = candidate;
        verify(pen, "pen tool remains available for continued editing");
        pen->trigger();
        editedPage->brushAppearance = BrushAppearance{QColor("#d02070"), 5.5, false};
        editedPage->setFocus();
        const QRectF pageArea = editedPage->inkArea();
        const QPoint start(qRound(pageArea.left() + .52 * pageArea.width()), qRound(pageArea.top() + .52 * pageArea.height()));
        const QPoint end(qRound(pageArea.left() + .57 * pageArea.width()), qRound(pageArea.top() + .55 * pageArea.height()));
        QTest::mousePress(editedPage, Qt::LeftButton, {}, start);
        QTest::mouseMove(editedPage, end);
        QTest::mouseRelease(editedPage, Qt::LeftButton, {}, end);
        app.processEvents();
        verify(editedPage->strokes.size() == originalStrokes.size() + 1,
               "destination can continue writing after erase and undo");
    }

    auto *save = action(desk, "保存笔记…");
    verify(save, "existing save entry point remains available");
    save->trigger();
    app.processEvents();
    QFile editedFile(notebookPathForTest);
    verify(editedFile.open(QIODevice::ReadOnly), "edited notebook remains readable");
    const QByteArray editedBytes = editedFile.readAll();
    editedFile.close();
    const auto edited = Notebook::fromJson(QJsonDocument::fromJson(editedBytes).object());
    verify(edited && edited->embeddedPdf == source && edited->pages.size() == 4,
           "save preserves the embedded PDF and all page-source mappings");
    bool persistedBrush = false;
    for (const auto &page : edited->pages) if (page.id == editedPage->property("pageId").toString() && !page.strokes.isEmpty()) {
        const auto &brush = page.strokes.last().brush;
        persistedBrush = brush.color == QColor("#d02070") && qAbs(brush.width - 5.5) < .001 && !brush.pressureSensitive;
    }
    verify(persistedBrush, "PDF notebook save preserves the new stroke's independent brush appearance");
    for (int i = 0; i < edited->pages.size(); ++i)
        verify(edited->pages[i].sourcePdfPage == expected->pages[i].sourcePdfPage &&
               edited->pages[i].strokes.size() == pages[i]->strokes.size(),
               "save preserves each mapped page and its edited ink");

    auto drawMark = [&](Paper *canvas, QPointF normalized) {
        const auto area = canvas->inkArea();
        const QPoint start(qRound(area.left() + normalized.x() * area.width()),
                           qRound(area.top() + normalized.y() * area.height()));
        const QPoint end(start.x() + 8, start.y() + 6);
        QTest::mousePress(canvas, Qt::LeftButton, {}, start);
        QTest::mouseMove(canvas, end);
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, end);
        app.processEvents();
    };
    auto drawUiStroke = [&](Paper *canvas, const QList<QPointF> &normalizedPath) {
        const auto area = canvas->inkArea();
        auto point = [&](QPointF normalized) {
            return QPoint(qRound(area.left() + normalized.x() * area.width()),
                          qRound(area.top() + normalized.y() * area.height()));
        };
        const QPoint start = point(normalizedPath.first());
        QTest::mousePress(canvas, Qt::LeftButton, {}, start);
        for (qsizetype i = 1; i < normalizedPath.size(); ++i)
            QTest::mouseMove(canvas, point(normalizedPath[i]));
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, point(normalizedPath.last()));
        app.processEvents();
    };
    auto drawDerivation = [&](Paper *canvas, bool secondFormula) {
        if (!secondFormula) {
            drawUiStroke(canvas, {{.15,.39},{.20,.49}});
            drawUiStroke(canvas, {{.15,.49},{.20,.39}});
            drawUiStroke(canvas, {{.26,.44},{.31,.44}});
            drawUiStroke(canvas, {{.285,.41},{.285,.47}});
            drawUiStroke(canvas, {{.37,.39},{.37,.49}});
            drawUiStroke(canvas, {{.43,.42},{.48,.42}});
            drawUiStroke(canvas, {{.43,.46},{.48,.46}});
            drawUiStroke(canvas, {{.53,.39},{.59,.39}});
            drawUiStroke(canvas, {{.59,.39},{.53,.44}});
            drawUiStroke(canvas, {{.53,.44},{.59,.44}});
        } else {
            drawUiStroke(canvas, {{.15,.69},{.18,.73}});
            drawUiStroke(canvas, {{.21,.69},{.18,.73}});
            drawUiStroke(canvas, {{.18,.73},{.18,.79}});
            drawUiStroke(canvas, {{.26,.74},{.31,.74}});
            drawUiStroke(canvas, {{.37,.69},{.37,.79}});
            drawUiStroke(canvas, {{.43,.72},{.48,.72}});
            drawUiStroke(canvas, {{.43,.76},{.48,.76}});
            drawUiStroke(canvas, {{.53,.69},{.59,.69}});
            drawUiStroke(canvas, {{.53,.69},{.59,.74}});
            drawUiStroke(canvas, {{.53,.74},{.59,.74}});
        }
    };
    Paper *thirdLecturePage = nullptr;
    Paper *fourthLecturePage = nullptr;
    for (auto *widget : desk.findChildren<QWidget *>())
        if (auto *canvas = dynamic_cast<Paper *>(widget)) {
            if (canvas->property("sourcePdfPage").toInt() == 2) thirdLecturePage = canvas;
            if (canvas->property("sourcePdfPage").toInt() == 3) fourthLecturePage = canvas;
        }
    verify(thirdLecturePage && fourthLecturePage,
           "the mixed-orientation lecture pages on either side of the insertion are available");
    if (thirdLecturePage && fourthLecturePage) {
        drawMark(thirdLecturePage, {.23, .36});
        drawMark(fourthLecturePage, {.71, .64});
        drawMark(thirdLecturePage, {.15, .18});
        const auto originalThirdId = thirdLecturePage->property("pageId").toString();
        const auto originalFourthId = fourthLecturePage->property("pageId").toString();
        const auto thirdStrokes = thirdLecturePage->strokes;
        const auto fourthStrokes = fourthLecturePage->strokes;
        verify(!thirdStrokes.isEmpty() && !fourthStrokes.isEmpty(),
               "UI marks are present on both source pages before insertion");

        QAction *insertPage = action(desk, "在当前页后插入空白页");
        verify(insertPage, "the notebook menu exposes insertion after the current page");
        if (insertPage) {
            insertPage->trigger();
            app.processEvents();
            insertPage->trigger();
            app.processEvents();
            QList<Paper *> insertedCanvases;
            for (auto *widget : desk.findChildren<QWidget *>())
                if (auto *canvas = dynamic_cast<Paper *>(widget);
                    canvas && canvas->objectName() == "notebookPage" &&
                    canvas->property("sourcePdfPage").toInt() == -1)
                    insertedCanvases.append(canvas);
            std::sort(insertedCanvases.begin(), insertedCanvases.end(), [&](Paper *left, Paper *right) {
                return left->mapTo(&desk, QPoint(0, 0)).y() < right->mapTo(&desk, QPoint(0, 0)).y();
            });
            verify(insertedCanvases.size() == 2,
                   "exactly two inserted blank lecture pages are available for writing");
            QList<QString> insertedPageIds;
            QList<QList<Stroke>> derivations;
            if (insertedCanvases.size() == 2) {
                for (int i = 0; i < insertedCanvases.size(); ++i) {
                    auto *canvas = insertedCanvases[i];
                    verify(canvas->strokes.isEmpty(), "each newly inserted page begins blank");
                    insertedPageIds.append(canvas->property("pageId").toString());
                    drawDerivation(canvas, i == 1);
                    derivations.append(canvas->strokes);
                    verify(canvas->strokes.size() == 10,
                           "a handwritten derivation is written on each inserted page through the UI");
                }
            }
            auto *saveAfterInsert = action(desk, "保存笔记…");
            verify(saveAfterInsert, "inserted lecture pages can use the normal save action");
            if (saveAfterInsert) saveAfterInsert->trigger();
            app.processEvents();

            verifyFileDialog(desk, "打开笔记…", notebookPathForTest,
                             "the inserted lecture pages reopen through the normal notebook action");
            app.processEvents();
            QFile insertedFile(notebookPathForTest);
            verify(insertedFile.open(QIODevice::ReadOnly), "inserted notebook can be read after reopen");
            const QByteArray insertedBytes = insertedFile.readAll();
            const auto inserted = Notebook::fromJson(QJsonDocument::fromJson(insertedBytes).object());
            verify(inserted && inserted->pages.size() == 6,
                   "two inserted blank pages persist in the lecture notebook");
            if (inserted && inserted->pages.size() == 6) {
                const QList<int> expectedSources = {0, 1, 2, -1, -1, 3};
                for (int i = 0; i < expectedSources.size(); ++i)
                    verify(inserted->pages[i].sourcePdfPage == expectedSources[i],
                           "reopened page order is lecture 3, two blank pages, then lecture 4");
                const auto &insertedThird = inserted->pages[2];
                verify(insertedThird.id == originalThirdId && inserted->pages[5].id == originalFourthId,
                       "the original lecture page identities remain attached to their PDF pages");
                verify(insertedThird.strokes.size() == thirdStrokes.size() &&
                       inserted->pages[5].strokes.size() == fourthStrokes.size(),
                       "both original lecture pages retain their annotations after save and reopen");
                for (int i = 0; i < thirdStrokes.size(); ++i)
                    verify(insertedThird.strokes[i].id == thirdStrokes[i].id &&
                           insertedThird.strokes[i].samples.first().page == thirdStrokes[i].samples.first().page,
                           "third-page annotation identities and alignment survive insertion");
                for (int i = 0; i < fourthStrokes.size(); ++i)
                    verify(inserted->pages[5].strokes[i].id == fourthStrokes[i].id &&
                           inserted->pages[5].strokes[i].samples.first().page == fourthStrokes[i].samples.first().page,
                           "fourth-page annotation identities and alignment survive insertion");
                for (int i = 3; i <= 4; ++i)
                    verify(inserted->pages[i].millimeters == insertedThird.millimeters,
                           "inserted pages retain the preceding page size and orientation");
                if (insertedCanvases.size() == 2 && derivations.size() == 2) {
                    for (int i = 0; i < 2; ++i) {
                        const auto &page = inserted->pages[i + 3];
                        verify(page.id == insertedPageIds[i] && page.strokes.size() == derivations[i].size(),
                               "each inserted page identity and derivation persist after reopen");
                        for (int stroke = 0; stroke < derivations[i].size() && stroke < page.strokes.size(); ++stroke) {
                            const auto &actual = page.strokes[stroke];
                            const auto &written = derivations[i][stroke];
                            verify(actual.id == written.id && actual.samples.size() == written.samples.size(),
                                   "inserted derivation stroke IDs and sample counts persist after reopen");
                            for (int sample = 0; sample < written.samples.size() && sample < actual.samples.size(); ++sample)
                                verify(actual.samples[sample].page == written.samples[sample].page,
                                       "every inserted derivation sample retains its normalized coordinate after reopen");
                        }
                    }
                }
                const QString insertedOutput = qEnvironmentVariable("INKMATE_INSERTED_NOTEBOOK_OUT");
                if (!insertedOutput.isEmpty()) {
                    QDir().mkpath(QFileInfo(insertedOutput).absolutePath());
                    QSaveFile output(insertedOutput);
                    verify(output.open(QIODevice::WriteOnly) && output.write(insertedBytes) == insertedBytes.size() && output.commit(),
                           "the exact six-page saved notebook is copied to the requested handoff path");
                }
            }
        }
    }
    const QString notebookOutput = qEnvironmentVariable("INKMATE_PDF_NOTEBOOK_OUT");
    if (!notebookOutput.isEmpty()) {
        QDir().mkpath(QFileInfo(notebookOutput).absolutePath());
        QSaveFile output(notebookOutput);
        verify(output.open(QIODevice::WriteOnly) && output.write(editedBytes) == editedBytes.size() && output.commit(),
               "Mac UI-saved notebook is copied to the requested cross-machine handoff path");
    }
    desk.close();
    return 0;
}
