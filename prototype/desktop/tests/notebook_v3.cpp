#include "../paper.h"
#include "../pdfexport.h"
#include "../recovery.h"
#include <QtTest>

class NotebookV3Test : public QObject {
    Q_OBJECT
private slots:
    void legacy_data() {
        QTest::addColumn<QString>("fixture");
        QTest::addColumn<int>("version");
        QTest::newRow("v1") << "prototype/desktop/tests/fixtures/paper-settings.inkmate" << 1;
        QTest::newRow("v2") << "tests/fixtures/classroom-lecture-six-pages.inkmate" << 2;
    }

    void legacy() {
        QFETCH(QString, fixture);
        QFETCH(int, version);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(QStringLiteral(INKMATE_REPO_ROOT) + "/" + fixture);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto old = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(old["version"].toInt(), version);
        auto loaded = Notebook::fromJson(old);
        QVERIFY(loaded && loaded->annotations.isEmpty());
        QCOMPARE(loaded->embeddedPdf, QByteArray::fromBase64(old["sourcePdfBase64"].toString().toLatin1()));
        QCOMPARE(loaded->pages.size(), old["pages"].toArray().size());
        for (int i = 0; i < loaded->pages.size(); ++i) {
            const auto page = old["pages"].toArray().at(i).toObject();
            QCOMPARE(loaded->pages[i].sourcePdfPage, page["sourcePdfPage"].toInt(-1));
            QCOMPARE(loaded->pages[i].strokes.size(), page["strokes"].toArray().size());
        }
        const auto upgraded = loaded->toJson();
        QCOMPARE(upgraded["version"].toInt(), 3);
        QFile saved(dir.filePath("upgraded.inkmate"));
        QVERIFY(saved.open(QIODevice::WriteOnly));
        const auto bytes = QJsonDocument(upgraded).toJson();
        QCOMPARE(saved.write(bytes), bytes.size());
        saved.close();
        QVERIFY(saved.open(QIODevice::ReadOnly));
        auto reopened = Notebook::fromJson(QJsonDocument::fromJson(saved.readAll()).object());
        QVERIFY(reopened);
        QCOMPARE(reopened->toJson(), upgraded);
        QString error;
        QVERIFY2(PdfExport::write(*reopened, dir.filePath("export.pdf"), &error), qPrintable(error));

        RecoveryStore store(dir.path());
        const auto path = store.checkpointPath(loaded->id, "legacy");
        auto lock = store.acquire(path);
        QVERIFY(lock);
        QFile checkpoint(path);
        QVERIFY(checkpoint.open(QIODevice::WriteOnly));
        checkpoint.write(QJsonDocument(QJsonObject{{"format","inkmate-recovery"},{"version",1},{"notebook",old}}).toJson());
        checkpoint.close();
        Notebook restored;
        QVERIFY(store.read(path, &restored));
        QVERIFY(store.write(path, restored, *lock, {}));
        QVERIFY(checkpoint.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(checkpoint.readAll()).object()["notebook"].toObject(), upgraded);
    }

    void annotations() {
        auto n = Notebook::create();
        auto &ink = n.pages.first().strokes;
        ink = {{2, Tool::Marker, {{{.6,.7},1,{},{},Qt::NoButton}}},
               {1, Tool::Pen, {{{.3,.4},2,{},{},Qt::NoButton}}}};
        const auto hash = Annotation::geometryHash(ink, {1,2});
        QCOMPARE(hash.size(), 64);
        QCOMPARE(Annotation::geometryHash(ink, {2,1}), hash);
        auto edited = ink;
        edited[0].samples[0].page.setY(.2);
        QVERIFY(Annotation::geometryHash(edited, {1,2}) != hash);
        QVERIFY(Annotation::geometryHash(ink, {1,3}).isEmpty());

        const QJsonObject note{
            {"anchorId", "b95ca3cd-caf0-46b9-9ad5-d23e608ec141"}, {"pageId", n.pages.first().id},
            {"strokeIds", QJsonArray{1,2}}, {"anchorHash", hash}, {"status", "understood"},
            {"requestVersion", 4}, {"stale", false}, {"tentativeText", "a+b"}, {"correctedText", "a-b"},
            {"hint", "检查符号"}, {"lectureRefs", QJsonArray{QJsonObject{
                {"pageIndex", 0}, {"label", "讲义第 1 页"}, {"snippet", "MAP 判决"}}}},
            {"messages", QJsonArray{
                QJsonObject{{"id","1"},{"role","learner"},{"text","为什么？"},{"source","android"},{"createdAt","2026-12-12T12:00:00Z"}},
                QJsonObject{{"id","2"},{"role","tutor"},{"text","看先验比"},{"source","desktop"},{"createdAt","2026-12-12T12:00:01.123Z"}}}}
        };
        auto doc = n.toJson();
        doc.remove("annotations");
        QVERIFY(Notebook::fromJson(doc));
        auto open = note;
        open["anchorId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        open["status"] = "open";
        open["strokeIds"] = QJsonArray{1};
        open["anchorHash"] = Annotation::geometryHash(ink, {1});
        for (auto key : {"correctedText", "lectureRefs", "messages"}) open.remove(key);
        doc["annotations"] = QJsonArray{note, open};
        auto loaded = Notebook::fromJson(QJsonDocument::fromJson(QJsonDocument(doc).toJson()).object());
        QVERIFY(loaded && loaded->annotations.size() == 2);
        QCOMPARE(loaded->annotations.first().toJson(), note);
        QVERIFY(!loaded->annotations.last().correctedText && loaded->annotations.last().messages.isEmpty());
        QCOMPARE(loaded->annotations.last().status, "open");
        QTemporaryDir dir;
        RecoveryStore store(dir.path());
        auto path = store.checkpointPath(n.id, "v3");
        auto lock = store.acquire(path);
        QVERIFY(lock && store.write(path, *loaded, *lock, {}));
        Notebook restored;
        QVERIFY(store.read(path, &restored));
        QCOMPARE(restored.toJson(), loaded->toJson());
        restored.pages.first().strokes.removeFirst();
        auto erased = Notebook::fromJson(restored.toJson());
        QVERIFY(erased && erased->annotations.first().stale && !erased->annotations.last().stale);
        QCOMPARE(erased->annotations.first().messages.size(), 2);

        auto rejects = [&](QString key, QJsonValue invalid) {
            auto bad = note;
            bad[key] = invalid;
            doc["annotations"] = QJsonArray{bad};
            QString error;
            return !Notebook::fromJson(doc, &error) && !error.isEmpty();
        };
        QVERIFY(rejects("status", "done"));
        QVERIFY(rejects("requestVersion", 0));
        QVERIFY(rejects("requestVersion", 1.5));
        QVERIFY(rejects("pageId", "missing"));
        QVERIFY(rejects("strokeIds", QJsonArray{}));
        QVERIFY(rejects("strokeIds", QJsonArray{1,1}));
        QVERIFY(rejects("anchorHash", "bad"));
        QVERIFY(rejects("messages", QJsonArray{QJsonObject{}}));
        doc["annotations"] = QJsonArray{note, note};
        QVERIFY(!Notebook::fromJson(doc));
    }

    void largePdfRecoveryUsesSidecarBlob() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        RecoveryStore store(dir.path());
        Notebook large = Notebook::create();
        large.title = "Large Textbook";
        large.embeddedPdf = QByteArray(1200 * 1024, 'P');
        large.pages.first().sourcePdfPage = 0;
        large.pages.first().strokes = {{1, Tool::Pen, {{{.2, .3}, 1, .5, {}, Qt::LeftButton}}}};

        const QString checkpoint = store.checkpointPath(large.id, "big");
        auto lock = store.acquire(checkpoint);
        QVERIFY(lock);
        QVERIFY(store.write(checkpoint, large, *lock));

        const QFileInfo recoveryInfo(checkpoint);
        QVERIFY(recoveryInfo.exists());
        QVERIFY(recoveryInfo.size() < 8192);

        const QString sha = QString::fromLatin1(
            QCryptographicHash::hash(large.embeddedPdf, QCryptographicHash::Sha256).toHex());
        const QString blobPath = dir.filePath("blobs/" + sha + ".pdf");
        const QFileInfo blobBefore(blobPath);
        QVERIFY(blobBefore.exists());
        QCOMPARE(blobBefore.size(), qint64(large.embeddedPdf.size()));

        QTest::qWait(20);
        large.pages.first().strokes.append({2, Tool::Pen, {{{.4, .5}, 2, .6, {}, Qt::LeftButton}}});
        QVERIFY(store.write(checkpoint, large, *lock));
        const QFileInfo blobAfter(blobPath);
        QCOMPARE(blobAfter.lastModified(), blobBefore.lastModified());

        Notebook restored;
        QVERIFY(store.read(checkpoint, &restored));
        QCOMPARE(restored.embeddedPdf, large.embeddedPdf);
        QCOMPARE(restored.pages.first().strokes.size(), 2);

        QVERIFY(store.remove(checkpoint, *lock));
        QVERIFY(!QFileInfo::exists(checkpoint));
        QVERIFY(!QFileInfo::exists(blobPath));
    }
};

QTEST_MAIN(NotebookV3Test)
#include "notebook_v3.moc"
