#define main prototype_entry
#include "../main.cpp"
#undef main

#include <QtTest>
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

static bool chooseFileDialog(QWidget &owner, const QString &actionLabel, const QString &path) {
    bool selected = false;
    QTimer poll;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, &owner, [&] {
        auto *file = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!file) return;
        file->setDirectory(QFileInfo(path).absolutePath());
        file->selectFile(path);
        const auto chosen = file->selectedFiles();
        if (!chosen.isEmpty() && QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath()) ==
                                 QDir::cleanPath(QFileInfo(path).absoluteFilePath())) {
            selected = true;
            file->accept();
        }
    });
    poll.start();
    auto *trigger = action(static_cast<Desk &>(owner), actionLabel);
    if (trigger) trigger->trigger();
    poll.stop();
    return selected;
}

static void verify(bool test, const char *message) {
    if (!test) throw std::runtime_error(message);
    qInfo().noquote() << message;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setOrganizationName("InkMate");
    app.setApplicationName("墨伴");
    QTemporaryDir temporary;
    verify(temporary.isValid(), "temporary acceptance directory is available");
    const QString sourcePath = temporary.filePath("fresh-original.pdf");
    const QString notebookPath = temporary.filePath("portable-lecture.inkmate");
    QByteArray source = sampleLecturePdf();
    const QString fixture = qEnvironmentVariable("INKMATE_PDF_FIXTURE");
    if (!fixture.isEmpty()) {
        QFile input(fixture);
        verify(input.open(QIODevice::ReadOnly), "acceptance fixture can be read");
        source = input.readAll();
    }
    QFile sourceFile(sourcePath);
    verify(sourceFile.open(QIODevice::WriteOnly) && sourceFile.write(source) == source.size(),
           "fresh temporary original PDF is written");
    sourceFile.close();

    Desk desk;
    desk.show();
    app.processEvents();
    verify(chooseFileDialog(desk, "导入 PDF 讲义…", sourcePath), "UI imports the PDF lecture");
    app.processEvents();

    QList<Paper *> pages;
    for (auto *widget : desk.findChildren<QWidget *>())
        if (auto *page = dynamic_cast<Paper *>(widget); page && page->property("sourcePdfPage").toInt() >= 0)
            pages.append(page);
    verify(pages.size() == 4, "the notebook contains one page for each PDF source page");
    Paper *rotated = nullptr;
    Paper *cropped = nullptr;
    for (auto *page : pages) {
        verify(!page->sourcePagePng.isEmpty(), "each notebook page holds a compressed real PDF render");
        if (page->property("sourcePdfPage").toInt() == 2) rotated = page;
        if (page->property("sourcePdfPage").toInt() == 3) cropped = page;
    }
    verify(rotated && qAbs(rotated->pageMillimeters.width() - 279.4) < .02 &&
           qAbs(rotated->pageMillimeters.height() - 215.9) < .02,
           "rotated PDF page keeps its effective landscape size");
    verify(cropped && qAbs(cropped->pageMillimeters.width() - 139.7) < .02 &&
           qAbs(cropped->pageMillimeters.height() - 197.202) < .03,
           "cropped PDF page keeps the crop box dimensions");

    verify(chooseFileDialog(desk, "保存笔记…", notebookPath), "the single-file PDF notebook is saved");
    QFile portableFile(notebookPath);
    verify(portableFile.open(QIODevice::ReadOnly), "saved notebook can be read");
    const auto portable = Notebook::fromJson(QJsonDocument::fromJson(portableFile.readAll()).object());
    verify(portable && portable->embeddedPdf == source && portable->pages.size() == 4,
           "saved notebook contains the exact original PDF bytes and source mappings");
    portableFile.close();
    verify(QFile::remove(sourcePath), "fresh temporary original is removed");

    verify(chooseFileDialog(desk, "打开笔记…", notebookPath), "notebook reopens without the original PDF");
    app.processEvents();
    rotated = nullptr;
    for (auto *widget : desk.findChildren<QWidget *>())
        if (auto *page = dynamic_cast<Paper *>(widget); page && page->property("sourcePdfPage").toInt() == 2)
            rotated = page;
    verify(rotated && !rotated->sourcePagePng.isEmpty() && rotated->strokes.isEmpty(),
           "reopened page renders from embedded PDF bytes");

    rotated->setFocus();
    const QRectF area = rotated->inkArea();
    const QPoint start(qRound(area.left() + .31 * area.width()), qRound(area.top() + .68 * area.height()));
    const QPoint end(qRound(area.left() + .36 * area.width()), qRound(area.top() + .71 * area.height()));
    QTest::mousePress(rotated, Qt::LeftButton, {}, start);
    QTest::mouseMove(rotated, end);
    QTest::mouseRelease(rotated, Qt::LeftButton, {}, end);
    app.processEvents();
    verify(rotated->strokes.size() == 1 && rotated->strokes.first().samples.first().page == QPointF(.31, .68),
           "reopened PDF page accepts normalized editable ink");
    auto *save = action(desk, "保存笔记…");
    verify(save, "existing save entry point remains available");
    save->trigger();
    app.processEvents();
    QFile editedFile(notebookPath);
    verify(editedFile.open(QIODevice::ReadOnly), "edited notebook remains readable");
    const auto edited = Notebook::fromJson(QJsonDocument::fromJson(editedFile.readAll()).object());
    verify(edited && edited->embeddedPdf == source && edited->pages[2].sourcePdfPage == 2 &&
           edited->pages[2].strokes.size() == 1 && edited->pages[2].strokes.first().samples.first().page == QPointF(.31, .68),
           "save preserves the embedded PDF and page-to-source mapping with editable normalized ink");
    desk.close();
    return 0;
}
