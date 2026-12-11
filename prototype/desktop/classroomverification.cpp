#include "classroomverification.h"

#include "buildmetadata.h"
#include "paper.h"
#include "pdfdocument.h"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QTemporaryDir>
#include <QThread>
#include <QWheelEvent>
#include <cstdio>

namespace {

QAction *findAction(QWidget &window, const QString &label) {
    for (auto *action : window.findChildren<QAction *>())
        if (action->objectName() == label || action->text() == label) return action;
    return nullptr;
}

bool selectFileDialog(QWidget &window, const QString &actionLabel, const QString &path, QString *error) {
    bool selected = false;
    QElapsedTimer timer;
    timer.start();
    QTimer poll;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, &window, [&] {
        auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!dialog) return;
        dialog->setDirectory(QFileInfo(path).absolutePath());
        dialog->selectFile(path);
        for (auto *edit : dialog->findChildren<QLineEdit *>()) edit->setText(path);
        const auto files = dialog->selectedFiles();
        if (!files.isEmpty() && QDir::cleanPath(QFileInfo(files.first()).absoluteFilePath()) ==
                                  QDir::cleanPath(QFileInfo(path).absoluteFilePath())) {
            selected = true;
            static_cast<QDialog *>(dialog)->accept();
        } else if (timer.elapsed() > 10000) {
            if (error) *error = "File picker did not accept the requested scratch path";
            dialog->reject();
        }
    });
    poll.start();
    auto *action = findAction(window, actionLabel);
    if (!action) {
        poll.stop();
        if (error) *error = "Missing normal UI action: " + actionLabel;
        return false;
    }
    action->trigger();
    poll.stop();
    return selected && (!error || error->isEmpty());
}

QList<Paper *> pagesInUi(QWidget &window) {
    QList<Paper *> pages;
    for (auto *widget : window.findChildren<QWidget *>())
        if (auto *page = dynamic_cast<Paper *>(widget)) pages.append(page);
    return pages;
}

void writeEvidence(const QString &path, QJsonObject &evidence) {
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(evidence).toJson(QJsonDocument::Indented));
        file.flush();
    }
    std::puts(QJsonDocument(evidence).toJson(QJsonDocument::Compact).constData());
    std::fflush(stdout);
}

void drawStroke(QWidget &window, Paper &page, const QPolygonF &normalized) {
    const QRectF area = page.inkArea();
    auto send = [&](QEvent::Type type, QPointF point, Qt::MouseButton button, Qt::MouseButtons buttons) {
        const QPointF local(area.left() + point.x() * area.width(), area.top() + point.y() * area.height());
        QMouseEvent event(type, local, page.mapToGlobal(local.toPoint()), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(&page, &event);
        QApplication::processEvents();
    };
    if (normalized.isEmpty()) return;
    window.activateWindow();
    page.setFocus();
    send(QEvent::MouseButtonPress, normalized.first(), Qt::LeftButton, Qt::LeftButton);
    for (qsizetype i = 1; i < normalized.size(); ++i)
        send(QEvent::MouseMove, normalized[i], Qt::NoButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, normalized.last(), Qt::LeftButton, Qt::NoButton);
}

QPolygonF path(qreal x, qreal y, qreal width, qreal height) {
    return {{x, y}, {x + width * .45, y - height * .35}, {x + width, y}};
}

bool verifyOutputPdf(const QString &path, const QList<QSizeF> &expected, const Notebook &fixture,
                     QJsonArray *actualDimensions, bool *annotationVisible, QJsonObject *visualEvidence,
                     QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) { *error = "Exported PDF cannot be read"; return false; }
    const QByteArray bytes = file.readAll();
    auto actual = PdfDocument::render(bytes, error);
    if (!actual) return false;
    if (actual->size() != expected.size()) { *error = "Exported PDF page count is not six"; return false; }
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const auto actualSize = (*actual)[i].sizeMillimeters;
        actualDimensions->append(QJsonArray{actualSize.width(), actualSize.height()});
        if (qAbs(actualSize.width() - expected[i].width()) > .12 ||
            qAbs(actualSize.height() - expected[i].height()) > .12) {
            *error = QString("Exported page %1 has unexpected dimensions").arg(i + 1);
            return false;
        }
    }
    auto original = PdfDocument::render(fixture.embeddedPdf, error);
    if (!original || original->size() != 4) return false;
    auto resembles = [](const QImage &a, const QImage &b, int maxMismatchPercent) {
        if (a.size() != b.size() || a.isNull()) return false;
        int samples = 0, mismatches = 0;
        for (int y = 2; y < a.height(); y += 7) for (int x = 2; x < a.width(); x += 7) {
            const QColor x1 = a.pixelColor(x,y), x2 = b.pixelColor(x,y);
            const int delta = qMax(qAbs(x1.red()-x2.red()), qMax(qAbs(x1.green()-x2.green()), qAbs(x1.blue()-x2.blue())));
            ++samples;
            if (delta > 48) ++mismatches;
        }
        return samples > 0 && mismatches * 100 <= samples * maxMismatchPercent;
    };
    QJsonArray pageMatches;
    const QList<int> exportedIndexes{0,1,2,5};
    for (int sourceIndex = 0; sourceIndex < 4; ++sourceIndex) {
        QImage out, base;
        out.loadFromData((*actual)[exportedIndexes[sourceIndex]].png, "PNG");
        base.loadFromData((*original)[sourceIndex].png, "PNG");
        const bool matched = resembles(out, base, 8);
        pageMatches.append(QJsonObject{{"exportPage",exportedIndexes[sourceIndex]+1},
                                       {"sourcePdfPage",sourceIndex},{"backgroundMatch",matched}});
        if (!matched) { *error = QString("Export page %1 does not match source PDF page %2 in the required order")
                            .arg(exportedIndexes[sourceIndex]+1).arg(sourceIndex+1); return false; }
    }
    visualEvidence->insert("orderedSourcePageMatches", pageMatches);
    QJsonArray insertedInk;
    for (int pageIndex : {3, 4}) {
        const QImage image = QImage::fromData(actual->at(pageIndex).png, "PNG");
        if (image.isNull()) { *error = "Cannot read inserted page image"; return false; }
        int visibleStrokes = 0;
        // PDF coordinates may round by a pixel. Require ink at every saved sample.
        for (const auto &stroke : fixture.pages[pageIndex].strokes) {
            bool visible = !stroke.samples.isEmpty();
            for (const auto &sample : stroke.samples) {
                const QPoint center(qRound(sample.page.x() * image.width()), qRound(sample.page.y() * image.height()));
                const QRect area = QRect(center - QPoint(2, 2), QSize(5, 5)).intersected(image.rect());
                bool found = false;
                for (int y = area.top(); !found && y <= area.bottom(); ++y)
                    for (int x = area.left(); x <= area.right(); ++x)
                        if (qGray(image.pixel(x, y)) < 180) { found = true; break; }
                if (!found) { visible = false; break; }
            }
            if (visible) ++visibleStrokes;
        }
        insertedInk.append(visibleStrokes);
        if (visibleStrokes != fixture.pages[pageIndex].strokes.size()) {
            *error = QString("Export page %1 is missing ink at the saved stroke positions").arg(pageIndex+1);
            return false;
        }
    }
    visualEvidence->insert("insertedPageVisibleStrokeCounts", insertedInk);
    QImage exported;
    exported.loadFromData((*actual)[2].png, "PNG");
    QImage sourcePage;
    sourcePage.loadFromData((*original)[2].png, "PNG");
    if (exported.size() != sourcePage.size()) { *error = "Annotated source page render has unexpected dimensions"; return false; }
    const QRect region(qRound(exported.width()*.63), qRound(exported.height()*.64),
                       qRound(exported.width()*.25), qRound(exported.height()*.25));
    int significantInkPixels = 0;
    for (int y = region.top(); y < qMin(region.bottom(), exported.height()); y += 2) {
        for (int x = region.left(); x < qMin(region.right(), exported.width()); x += 2) {
            const QColor a = exported.pixelColor(x, y), b = sourcePage.pixelColor(x, y);
            const int delta = qMax(qAbs(a.red()-b.red()), qMax(qAbs(a.green()-b.green()), qAbs(a.blue()-b.blue())));
            if (delta > 48) ++significantInkPixels;
        }
    }
    *annotationVisible = significantInkPixels >= 8;
    visualEvidence->insert("page",3);
    visualEvidence->insert("normalizedRegion",QJsonArray{.63,.64,.25,.25});
    visualEvidence->insert("perChannelDeltaThreshold",48);
    visualEvidence->insert("sampleStepPixels",2);
    visualEvidence->insert("significantInkPixels",significantInkPixels);
    if (!*annotationVisible) { *error = "Added annotation was not visibly distinct from source background in its localized page region"; return false; }
    return true;
}

} // namespace

int verifyClassroomLecture(QApplication &app, QWidget &window, const QStringList &arguments) {
    QJsonObject evidence{{"mode", "installed-app-classroom-lecture"}, {"ok", false}};
    QString scratch = arguments.value(3);
    const QString input = QFileInfo(arguments.value(2)).absoluteFilePath();
    QString message;
    QString importedPath;
    QString outputPath;
    QString logPath;
    auto finish = [&](bool ok, const QString &reason) {
        evidence.insert("ok", ok);
        evidence.insert("message", reason);
        evidence.insert("version", QString::fromStdString(BuildMetadata::current().version));
        evidence.insert("commit", QString::fromStdString(BuildMetadata::current().commit));
        evidence.insert("input", input);
        if (!importedPath.isEmpty()) evidence.insert("scratchCopy", importedPath);
        if (!outputPath.isEmpty()) evidence.insert("outputPdf", outputPath);
        if (!logPath.isEmpty()) writeEvidence(logPath, evidence);
        else std::puts(QJsonDocument(evidence).toJson(QJsonDocument::Compact).constData());
        return ok ? 0 : 1;
    };
    if (arguments.size() < 4 || scratch.isEmpty()) return finish(false, "Usage: --verify-classroom-lecture INPUT.inkmate SCRATCH_DIRECTORY");
    scratch = QFileInfo(scratch).absoluteFilePath();
    QDir().mkpath(scratch);
    const QString canonicalScratch = QFileInfo(scratch).canonicalFilePath();
    if (canonicalScratch.isEmpty() || !QFileInfo(input).isFile()) return finish(false, "Input file or scratch directory is unavailable");
    logPath = QDir(canonicalScratch).filePath("classroom-verification.json");
    importedPath = QDir(canonicalScratch).filePath("lecture-copy.inkmate");
    outputPath = QDir(canonicalScratch).filePath("lecture-annotated.pdf");
    QFile originalInput(input);
    if (!originalInput.open(QIODevice::ReadOnly)) return finish(false, "Supplied notebook cannot be read");
    const QByteArray originalHash = QCryptographicHash::hash(originalInput.readAll(), QCryptographicHash::Sha256);
    if (!QFile::copy(input, importedPath)) return finish(false, "Could not copy the supplied notebook into scratch");
    QFile sourceFile(importedPath);
    if (!sourceFile.open(QIODevice::ReadOnly)) return finish(false, "Scratch copy cannot be read");
    const QByteArray notebookBytes = sourceFile.readAll();
    sourceFile.close();
    QJsonParseError parse;
    const QJsonDocument notebookDoc = QJsonDocument::fromJson(notebookBytes, &parse);
    QString parseError;
    auto notebook = parse.error == QJsonParseError::NoError && notebookDoc.isObject()
        ? Notebook::fromJson(notebookDoc.object(), &parseError) : std::optional<Notebook>{};
    if (!notebook || notebook->pages.size() != 6 || notebook->embeddedPdf.isEmpty())
        return finish(false, "Scratch copy is not the expected six-page portable lecture notebook: " + parseError);
    const QList<int> expectedSources{0, 1, 2, -1, -1, 3};
    const QList<int> expectedStrokeCounts{0, 0, 3, 10, 10, 1};
    const QList<QSizeF> expectedSizes{{209.9028,297.0389},{297.0389,209.9028},{279.4,215.9},
                                      {279.4,215.9},{279.4,215.9},{139.7,197.2028}};
    QList<QSizeF> pageSizes;
    for (qsizetype i = 0; i < notebook->pages.size(); ++i) {
        const auto &page = notebook->pages[i];
        if (page.sourcePdfPage != expectedSources[i] || page.strokes.size() != expectedStrokeCounts[i] ||
            qAbs(page.millimeters.width()-expectedSizes[i].width())>.12 ||
            qAbs(page.millimeters.height()-expectedSizes[i].height())>.12) return finish(false, "Input page order or physical dimensions differ from the final six-page acceptance fixture");
        pageSizes.append(page.millimeters);
    }
    evidence.insert("fixturePageOrder", QJsonArray{0, 1, 2, -1, -1, 3});
    evidence.insert("fixtureStrokeCounts", QJsonArray{0, 0, 3, 10, 10, 1});
    evidence.insert("sourcePdfPages", 4);
    QString openError;
    if (!selectFileDialog(window, "打开笔记…", importedPath, &openError)) return finish(false, "Normal UI could not open the scratch copy: " + openError);
    app.processEvents();
    auto pages = pagesInUi(window);
    if (pages.size() != 6) return finish(false, "Normal UI did not open six editable pages");
    Paper *target = nullptr;
    for (auto *page : pages) if (page->property("sourcePdfPage").toInt() == 2) { target = page; break; }
    if (!target || target->strokes.size() != 3 || target->sourcePagePng.isEmpty()) return finish(false, "Page 3 background or existing ink did not load from the portable notebook");
    const QSize beforeZoom = target->size();
    QWheelEvent zoom(QPointF(target->width()/2.0, target->height()/2.0), target->mapToGlobal(target->rect().center()),
                     QPoint(), QPoint(0, 480), Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(target, &zoom);
    app.processEvents();
    evidence.insert("zoomed", target->size() != beforeZoom);
    if (target->size() == beforeZoom) return finish(false, "Normal UI zoom gesture did not change the page view");
    const QString continueMarker = QDir(canonicalScratch).filePath("continue");
    if (QFileInfo::exists(continueMarker)) return finish(false, "Continue marker must be absent before first ink");
    drawStroke(window, *target, path(.67, .72, .12, .035));
    if (target->strokes.size() != 4) return finish(false, "First UI annotation did not produce editable ink");
    evidence.insert("phase", "awaiting_network_cut");
    evidence.insert("firstInkStrokeCount", target->strokes.size());
    evidence.insert("continueMarker", QDir(canonicalScratch).filePath("continue"));
    constexpr qint64 waitLimitMs = 15 * 60 * 1000;
    evidence.insert("waitLimitSeconds", waitLimitMs / 1000);
    writeEvidence(logPath, evidence);
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (!QFileInfo::exists(continueMarker) && waitTimer.elapsed() < waitLimitMs) {
        app.processEvents();
        QThread::msleep(40);
    }
    if (!QFileInfo::exists(continueMarker)) return finish(false, "Timed out waiting for the offline continuation marker");
    evidence.insert("continuationMarkerObserved", true);
    evidence.insert("networkCutWaitReleased", true);
    evidence.remove("phase");
    if (auto *pen = findAction(window, "钢笔")) pen->trigger(); else return finish(false, "Pen tool is missing from normal UI");
    drawStroke(window, *target, path(.68, .77, .12, .035));
    if (target->strokes.size() != 5) return finish(false, "Writing did not continue after the deterministic network wait");
    if (auto *eraser = findAction(window, "整笔擦")) eraser->trigger(); else return finish(false, "Whole-stroke eraser is missing from normal UI");
    drawStroke(window, *target, QPolygonF{{.72,.755},{.75,.755}});
    if (target->strokes.size() != 4) return finish(false, "UI eraser did not remove the continued stroke");
    if (auto *undo = findAction(window, "撤销")) undo->trigger(); else return finish(false, "Undo is missing from normal UI");
    app.processEvents();
    if (target->strokes.size() != 5) return finish(false, "Undo did not restore the erased stroke");
    if (auto *pen = findAction(window, "钢笔")) pen->trigger();
    drawStroke(window, *target, path(.68, .82, .13, .035));
    if (target->strokes.size() != 6) return finish(false, "Writing did not continue after erase and undo");
    auto *save = findAction(window, "保存笔记…");
    if (!save) return finish(false, "Normal UI save action is missing");
    save->trigger(); app.processEvents();
    QFile saved(importedPath);
    if (!saved.open(QIODevice::ReadOnly)) return finish(false, "Updated source notebook cannot be read");
    const auto savedDoc = QJsonDocument::fromJson(saved.readAll());
    auto editable = Notebook::fromJson(savedDoc.object(), &parseError);
    if (!editable || editable->embeddedPdf != notebook->embeddedPdf || editable->pages.size()!=6)
        return finish(false, "Saved notebook lost lecture pages or embedded PDF");
    QJsonArray savedCounts;
    const auto originalPages = notebook->toJson().value("pages").toArray();
    const auto savedPages = editable->toJson().value("pages").toArray();
    for (int i = 0; i < savedPages.size(); ++i) {
        const auto &page = editable->pages[i];
        const auto originalInk = originalPages[i].toObject().value("strokes").toArray();
        const auto savedInk = savedPages[i].toObject().value("strokes").toArray();
        savedCounts.append(savedInk.size());
        if (page.id != notebook->pages[i].id || page.sourcePdfPage != expectedSources[i] ||
            qAbs(page.millimeters.width() - pageSizes[i].width()) > .12 ||
            qAbs(page.millimeters.height() - pageSizes[i].height()) > .12 ||
            savedInk.size() != originalInk.size() + (i == 2 ? 3 : 0))
            return finish(false, QString("Saved page %1 changed identity, order, dimensions or ink count").arg(i+1));
        for (int j = 0; j < originalInk.size(); ++j)
            if (savedInk[j] != originalInk[j])
                return finish(false, QString("Existing ink changed on saved page %1").arg(i+1));
    }
    evidence.insert("sourceStillEditable", true);
    evidence.insert("pageStrokeCountsAfterContinuation", savedCounts);
    if (!selectFileDialog(window, "exportPdf", outputPath, &openError)) return finish(false, "Normal UI exportPdf action could not export the annotated PDF: " + openError);
    app.processEvents();
    bool annotationVisible = false;
    QJsonArray actualDimensions;
    QJsonObject visualEvidence;
    if (!verifyOutputPdf(outputPath, pageSizes, *notebook, &actualDimensions,
                         &annotationVisible, &visualEvidence, &message)) return finish(false, message);
    QFile unchangedInput(input);
    if (!unchangedInput.open(QIODevice::ReadOnly) || QCryptographicHash::hash(unchangedInput.readAll(), QCryptographicHash::Sha256) != originalHash)
        return finish(false, "Original supplied notebook changed during verification");
    evidence.insert("exportPages", 6);
    evidence.insert("exportAction", "exportPdf");
    evidence.insert("exportDimensionsMm", actualDimensions);
    evidence.insert("annotationVisibleInPdf", annotationVisible);
    evidence.insert("annotationVisualCheck", visualEvidence);
    evidence.insert("originalInputUnchanged", true);
    evidence.insert("phase", "complete");
    return finish(true, "Installed app continued the final portable lecture after the wait point, saved editable ink, and exported six ordered pages");
}
