#define main prototype_entry
#include "../main.cpp"
#undef main

#include <QtTest>
#include <QFileDialog>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <cstdlib>

static void check(bool value, const char *message) {
    std::fprintf(stderr, "%s: %s\n", value ? "PASS" : "FAIL", message);
    std::fflush(stderr);
    if (!value) std::exit(EXIT_FAILURE);
}

static void writeStroke(Paper *paper, qreal x, qreal y) {
    const QRectF area = paper->inkArea();
    const QPoint start(qRound(area.left() + x * area.width()), qRound(area.top() + y * area.height()));
    const QPoint end = start + QPoint(34, 18);
    QTest::mousePress(paper, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(paper, end, 15);
    QTest::mouseRelease(paper, Qt::LeftButton, Qt::NoModifier, end);
    QCoreApplication::processEvents();
}

static void clickAction(Desk &desk, const QString &label) {
    for (QAction *action : desk.findChildren<QAction *>()) {
        if (action->text() == label) { action->trigger(); QCoreApplication::processEvents(); return; }
    }
    qFatal("Missing UI action: %s", qPrintable(label));
}

static bool configureGridThroughUi(Desk &desk) {
    bool applied = false;
    QTimer poll;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != "paperSettingsDialog") return;
        auto *style = dialog->findChild<QComboBox *>("paperStyle");
        auto *spacing = dialog->findChild<QDoubleSpinBox *>("gridSideMm");
        if (!style || !spacing) return;
        style->setCurrentIndex(style->findData("grid"));
        spacing->setValue(5);
        dialog->findChild<QPushButton *>("paperSettingsApply")->click();
        applied = true;
    });
    poll.start();
    clickAction(desk, "纸张设置…");
    poll.stop();
    return applied;
}

static bool saveThroughUi(Desk &desk, const QString &path) {
    bool selected = false;
    QTimer poll;
    poll.setInterval(10);
    QObject::connect(&poll, &QTimer::timeout, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            if (dialog->directory().absolutePath() != QFileInfo(path).absolutePath()) {
                dialog->setDirectory(QFileInfo(path).absolutePath());
                for (auto *edit : dialog->findChildren<QLineEdit *>()) edit->setText(path);
                dialog->selectFile(path);
                return;
            }
            const auto paths = dialog->selectedFiles();
            if (!paths.isEmpty() && QDir::cleanPath(paths.first()) == QDir::cleanPath(path)) {
                static_cast<QDialog *>(dialog)->accept();
                selected = true;
            } else {
                for (auto *edit : dialog->findChildren<QLineEdit *>()) edit->setText(path);
                dialog->selectFile(path);
            }
        }
    });
    poll.start();
    clickAction(desk, "保存笔记…");
    poll.stop();
    return selected && QFileInfo::exists(path);
}

// A failed restore must leave its checkpoint available even after another notebook is edited.
static void verifyFailedTransitions(const QString &root) {
    qputenv("INKMATE_RECOVERY_DIR", root.toUtf8());
    RecoveryStore store(root);
    Notebook orphan = Notebook::create();
    orphan.embeddedPdf = "unrenderable PDF";
    orphan.pages.first().sourcePdfPage = 0;
    const auto orphanFile = store.checkpointPath(orphan.id, "interrupted");
    {
        auto lock = store.acquire(orphanFile);
        check(lock && store.write(orphanFile, orphan, *lock), "unrenderable checkpoint staged");
    }
    const auto invalidFile = QDir(root).filePath("invalid.inkmate");
    QFile invalid(invalidFile);
    check(invalid.open(QIODevice::WriteOnly) && invalid.write("{}") == 2, "invalid open target staged");
    invalid.close();
    enum class Step { Restore, CancelPicker, OpenInvalid, Close };
    Step step = Step::Restore;
    QTimer watchdog;
    QObject::connect(&watchdog, &QTimer::timeout, [] { qFatal("Timed out exercising document transitions"); });
    watchdog.start(30000);
    int restoreErrors = 0, discardRequests = 0, openErrors = 0, closeRequests = 0;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, [&] {
        auto *modal = QApplication::activeModalWidget();
        if (auto *box = qobject_cast<QMessageBox *>(modal)) {
            if (box->button(QMessageBox::Yes)) box->button(QMessageBox::Yes)->click();
            else if (box->button(QMessageBox::Ok)) {
                if (step == Step::Restore) ++restoreErrors; else ++openErrors;
                box->button(QMessageBox::Ok)->click();
            } else if (step == Step::Close) { ++closeRequests; box->button(QMessageBox::Cancel)->click(); }
            else { ++discardRequests; box->button(QMessageBox::Discard)->click(); }
        } else if (auto *dialog = qobject_cast<QFileDialog *>(modal)) {
            if (step == Step::CancelPicker) dialog->reject();
            else {
                dialog->setDirectory(root);
                for (auto *edit : dialog->findChildren<QLineEdit *>()) edit->setText(invalidFile);
                dialog->selectFile(invalidFile);
                static_cast<QDialog *>(dialog)->accept();
            }
        }
    });
    poll.start(10);
    Desk desk;
    desk.show();
    check(QTest::qWaitFor([&] { return restoreErrors == 1; }, 10000), "restore fails through the UI");
    Paper *canvas = nullptr;
    for (QWidget *widget : desk.findChildren<QWidget *>()) if ((canvas = dynamic_cast<Paper *>(widget))) break;
    check(canvas != nullptr, "scratch canvas available after failed restore");
    writeStroke(canvas, .3, .4);
    QDir directory(root);
    const auto checkpoints = [&] { return directory.entryList({"*.recovery.json"}, QDir::Files); };
    check(QTest::qWaitFor([&] { return checkpoints().size() == 2; }, 5000),
          "scratch ink has a separate checkpoint after restore fails");
    Notebook preserved;
    check(store.read(orphanFile, &preserved) && preserved.toJson() == orphan.toJson(),
          "failed restore leaves original recoverable content intact");
    for (Step attempt : {Step::CancelPicker, Step::OpenInvalid}) {
        step = attempt;
        clickAction(desk, "打开笔记…");
        check(canvas->strokes.size() == 1 && checkpoints().size() == 2, "aborted replacement keeps ink and recovery");
        step = Step::Close;
        check(!desk.close(), "current notebook still prompts before close");
    }
    check(discardRequests == 2 && closeRequests == 2 && openErrors == 1, "both open failure paths retain dirty state");
}

static int childMain(QApplication &app, const QStringList &args) {
    Desk desk([](QString, QJsonObject body, TutorScheduler::Completion done){
        body["hint"] = "Check the sign";
        body["reply"] = "Look at the prior ratio";
        done(body);
    });
    if (args.at(1) == "--discard") {
        desk.show(); app.processEvents();
        Paper *canvas = nullptr;
        for (QWidget *widget : desk.findChildren<QWidget *>()) if ((canvas = dynamic_cast<Paper *>(widget))) break;
        if (!canvas) return 25;
        writeStroke(canvas, .2, .2);
        QTest::qWait(850);
        QTimer poll;
        poll.setInterval(10);
        QObject::connect(&poll, &QTimer::timeout, [&] {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Discard)->click();
        });
        poll.start();
        desk.close();
        poll.stop();
        const QDir root(RecoveryStore::defaultRootDirectory());
        const bool removed = root.entryList({"*.recovery.json"}, QDir::Files).isEmpty();
        if (removed) { fprintf(stdout, "DISCARD_OK\n"); fflush(stdout); return 0; }
        return 24;
    }
    if (args.at(1) == "--writer" || args.at(1) == "--writer-unsaved") {
        desk.show();
        app.processEvents();
        auto pages = [&] {
            QList<Paper *> result;
            for (QWidget *widget : desk.findChildren<QWidget *>())
                if (auto *candidate = dynamic_cast<Paper *>(widget)) result.append(candidate);
            return result;
        };
        writeStroke(pages().first(), .21, .22);
        auto *first = pages().first();
        first->selection = {first->strokes.first().id};
        first->selected();
        desk.findChild<QPushButton *>("ask")->click();
        auto *input = desk.findChild<QWidget *>("thread")->findChild<QLineEdit *>();
        for (const auto &question : {"Which sign?", "Why?"}) {
            input->setText(question);
            QTest::keyClick(input, Qt::Key_Return);
        }
        clickAction(desk, "添加下一页");
        writeStroke(pages().last(), .31, .35);
        auto *second = pages().last();
        second->selection = {second->strokes.first().id};
        second->selected(); // A margin note without a follow-up is still saved.
        if (args.at(1) == "--writer" && !saveThroughUi(desk, args.at(2))) return 21;
        if (!configureGridThroughUi(desk)) return 26;
        // Keep generating UI events on page two. The bounded checkpoint timer must fire.
        QElapsedTimer elapsed; elapsed.start();
        while (elapsed.elapsed() < 1400) {
            writeStroke(pages().at(1), .41, .47);
            QThread::msleep(25);
        }
        clickAction(desk, "添加下一页");
        writeStroke(pages().last(), .51, .57);
        QElapsedTimer checkpointDeadline; checkpointDeadline.start();
        bool confirmedSnapshot = false;
        const QString recoveryRoot = RecoveryStore::defaultRootDirectory();
        RecoveryStore store(recoveryRoot);
        while (checkpointDeadline.elapsed() < 5000 && !confirmedSnapshot) {
            const QDir recoveryDirectory(recoveryRoot);
            for (const QString &name : recoveryDirectory.entryList({"*.recovery.json"}, QDir::Files)) {
                const QString file = recoveryDirectory.absoluteFilePath(name);
                Notebook snapshot;
                if (!store.read(file, &snapshot)) continue;
                if (snapshot.pages.size() == 3 && snapshot.pages[0].strokes.size() == 1 &&
                    snapshot.pages[1].strokes.size() >= 2 && !snapshot.pages[2].strokes.isEmpty()) {
                    confirmedSnapshot = true;
                    break;
                }
            }
            if (!confirmedSnapshot) { app.processEvents(); QThread::msleep(20); }
        }
        if (!confirmedSnapshot) return 22;
        fprintf(stdout, "WRITER_READY\n"); fflush(stdout);
        return app.exec();
    }

    QTimer poll;
    poll.setInterval(10);
    bool restored = false;
    QObject::connect(&poll, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            box->button(QMessageBox::Yes)->click();
            QTimer::singleShot(100, &desk, [&] {
                QList<Paper *> pages;
                for (QWidget *widget : desk.findChildren<QWidget *>())
                    if (auto *candidate = dynamic_cast<Paper *>(widget)) pages.append(candidate);
                if (pages.size() != 3 || pages[0]->strokes.size() != 1 || pages[1]->strokes.size() < 2 || pages[2]->strokes.isEmpty() ||
                    pages[1]->paperStyle != "grid" || pages[1]->gridSpacing != 5) return;
                if (!desk.windowTitle().contains("恢复")) return;
                writeStroke(pages[2], .72, .68);
                if (pages[2]->strokes.size() < 2) return;
                if (args.at(1) == "--recover-unsaved") {
                    if (args.size() < 3 || !saveThroughUi(desk, args.at(2))) return;
                } else clickAction(desk, "保存笔记…");
                restored = true;
                fprintf(stdout, "RECOVERED_READY\n"); fflush(stdout);
                app.quit();
            });
            poll.stop();
        }
    });
    poll.start();
    desk.show();
    app.processEvents();
    return app.exec() == 0 && restored ? 0 : 23;
}

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setOrganizationName("InkMateRecoveryTest");
    app.setApplicationName("InkMateRecoveryTest");
    const QStringList args = app.arguments();
    if (args.size() > 2 && args.at(1) == "--interrupt-save") {
        QSaveFile interrupted(args.at(2));
        const QByteArray partial("{\"format\":\"incomplete interrupted save\"");
        if (!interrupted.open(QIODevice::WriteOnly) || interrupted.write(partial) != partial.size() || !interrupted.flush()) return 31;
        fprintf(stdout, "SAVE_TEMP_WRITTEN\n"); fflush(stdout);
        for (;;) QThread::msleep(1000);
    }
    if (args.size() > 1 && (args.at(1) == "--writer" || args.at(1) == "--writer-unsaved" || args.at(1) == "--recover-saved" || args.at(1) == "--recover-unsaved" || args.at(1) == "--discard")) return childMain(app, args);

    QTemporaryDir temporary;
    check(temporary.isValid(), "isolated process test directory exists");
    verifyFailedTransitions(temporary.filePath("failed-transitions"));
    const QString recoveryDir = temporary.filePath("profile/recovery");
    RecoveryStore isolated(recoveryDir);
    check(isolated.acquire(isolated.checkpointPath("fresh", "first-session")) != nullptr,
          "a checkpoint lock can be acquired before the recovery directory exists");
    const QString savedPath = temporary.filePath("lesson.inkmate");
    QProcess writer;
    writer.setProcessChannelMode(QProcess::MergedChannels);
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("INKMATE_RECOVERY_DIR", recoveryDir);
    env.insert("HOME", temporary.filePath("home"));
    env.insert("QT_QPA_PLATFORM", "offscreen");
    writer.setProcessEnvironment(env);
    writer.setProgram(QCoreApplication::applicationFilePath());
    writer.setArguments({"--writer", savedPath});
    writer.start();
    check(writer.waitForStarted(), "writer process starts in an isolated profile");
    QByteArray writerOutput;
    QElapsedTimer readyDeadline; readyDeadline.start();
    while (!writerOutput.contains("WRITER_READY") && readyDeadline.elapsed() < 20000 && writer.state() != QProcess::NotRunning) {
        if (writer.canReadLine()) writerOutput += writer.readLine();
        else writer.waitForReadyRead(500);
    }
    writerOutput += writer.readAllStandardOutput();
    if (!writerOutput.contains("WRITER_READY")) qCritical().noquote() << "writer stdout:" << writerOutput << "exit:" << writer.exitCode();
    check(writerOutput.contains("WRITER_READY"), "UI save and bounded multi-page checkpoint complete before termination");
    check(QFileInfo::exists(savedPath), "portable notebook was saved through the normal UI action");
    check(isolated.pending().isEmpty(), "a second process cannot claim or discard the live writer checkpoint");
    writer.kill();
    check(writer.waitForFinished(10000), "only the spawned writer process is terminated");

    QProcess interruptedSave;
    interruptedSave.setProcessChannelMode(QProcess::MergedChannels);
    interruptedSave.setProcessEnvironment(env);
    interruptedSave.setProgram(QCoreApplication::applicationFilePath());
    interruptedSave.setArguments({"--interrupt-save", savedPath});
    interruptedSave.start();
    check(interruptedSave.waitForStarted(), "atomic-save interruption process starts in the temporary profile");
    QByteArray interruptOutput;
    QElapsedTimer interruptDeadline; interruptDeadline.start();
    while (!interruptOutput.contains("SAVE_TEMP_WRITTEN") && interruptDeadline.elapsed() < 5000 && interruptedSave.state() != QProcess::NotRunning) {
        if (interruptedSave.canReadLine()) interruptOutput += interruptedSave.readLine();
        else interruptedSave.waitForReadyRead(250);
    }
    check(interruptOutput.contains("SAVE_TEMP_WRITTEN"), "replacement bytes are flushed to the atomic temporary file before termination");
    interruptedSave.kill();
    check(interruptedSave.waitForFinished(10000), "only the spawned interrupted-save process is terminated");
    QFile savedAfterInterruption(savedPath);
    check(savedAfterInterruption.open(QIODevice::ReadOnly), "previously saved notebook remains available after interrupted replacement");
    QJsonParseError savedParse;
    const auto savedDocument = QJsonDocument::fromJson(savedAfterInterruption.readAll(), &savedParse);
    savedAfterInterruption.close();
    auto savedNotebook = Notebook::fromJson(savedDocument.object());
    check(savedParse.error == QJsonParseError::NoError && savedNotebook && savedNotebook->pages.size() == 2,
          "atomic interrupted save leaves the prior portable notebook readable");
    check(savedDocument.object()["version"].toInt() == 3 && savedNotebook->annotations.size() == 2 &&
          savedNotebook->annotations.last().pageId == savedNotebook->pages[1].id &&
          !savedNotebook->annotations.last().hint.isEmpty() && savedNotebook->annotations.last().messages.isEmpty() &&
          savedNotebook->annotations.first().messages.size() == 4 &&
          savedNotebook->annotations.first().messages[2].text == "Why?",
          "two questions and replies are saved through the desktop discussion UI");
    const auto confirmedCheckpoints = isolated.pending();
    Notebook checkpointAfterInterruption;
    check(confirmedCheckpoints.size() == 1 && isolated.read(confirmedCheckpoints.first(), &checkpointAfterInterruption) &&
          checkpointAfterInterruption.pages.size() == 3 && !checkpointAfterInterruption.pages[2].strokes.isEmpty(),
          "independent last recovery checkpoint remains readable after interrupted save");

    check(checkpointAfterInterruption.toJson()["annotations"] == savedDocument.object()["annotations"],
          "crashed writer retains the same discussion and anchor in its checkpoint");
    QProcess recovery;
    recovery.setProcessChannelMode(QProcess::MergedChannels);
    recovery.setProcessEnvironment(env);
    recovery.setProgram(QCoreApplication::applicationFilePath());
    recovery.setArguments({"--recover-saved"});
    recovery.start();
    check(recovery.waitForStarted(), "fresh process starts in the isolated profile");
    QByteArray recoveryOutput;
    QElapsedTimer recoveryDeadline; recoveryDeadline.start();
    while (!recoveryOutput.contains("RECOVERED_READY") && recoveryDeadline.elapsed() < 15000 && recovery.state() != QProcess::NotRunning) {
        if (recovery.canReadLine()) recoveryOutput += recovery.readLine();
        else recovery.waitForReadyRead(500);
    }
    recoveryOutput += recovery.readAllStandardOutput();
    if (!recoveryOutput.contains("RECOVERED_READY") && recovery.state() != QProcess::NotRunning) { recovery.kill(); recovery.waitForFinished(5000); }
    check(recoveryOutput.contains("RECOVERED_READY"), "fresh process restores the confirmed checkpoint through the normal UI");
    check(recovery.waitForFinished(5000), "restored UI saves and exits normally");
    check(recovery.exitCode() == 0 && recoveryOutput.contains("RECOVERED_READY"),
          "reopened window preserves page order, ink, and save editability after SIGKILL");

    const QString unsavedRecoveryDir = temporary.filePath("unsaved-profile/recovery");
    const QString recoveredUnsavedPath = temporary.filePath("unsaved-recovered.inkmate");
    auto unsavedEnv = env;
    unsavedEnv.insert("INKMATE_RECOVERY_DIR", unsavedRecoveryDir);
    QProcess unsavedWriter;
    unsavedWriter.setProcessChannelMode(QProcess::MergedChannels);
    unsavedWriter.setProcessEnvironment(unsavedEnv);
    unsavedWriter.setProgram(QCoreApplication::applicationFilePath());
    unsavedWriter.setArguments({"--writer-unsaved", temporary.filePath("never-saved.inkmate")});
    unsavedWriter.start();
    check(unsavedWriter.waitForStarted(), "new unsaved notebook process starts in a separate profile");
    QByteArray unsavedWriterOutput;
    QElapsedTimer unsavedDeadline; unsavedDeadline.start();
    while (!unsavedWriterOutput.contains("WRITER_READY") && unsavedDeadline.elapsed() < 15000 && unsavedWriter.state() != QProcess::NotRunning) {
        if (unsavedWriter.canReadLine()) unsavedWriterOutput += unsavedWriter.readLine();
        else unsavedWriter.waitForReadyRead(500);
    }
    unsavedWriterOutput += unsavedWriter.readAllStandardOutput();
    check(unsavedWriterOutput.contains("WRITER_READY"), "unsaved notebook has an atomically readable multi-page recovery point");
    unsavedWriter.kill();
    check(unsavedWriter.waitForFinished(10000), "only the spawned unsaved writer process is terminated");
    RecoveryStore unsavedStore(unsavedRecoveryDir);
    const auto unsavedCheckpoints = unsavedStore.pending();
    Notebook unsavedSnapshot; QString unsavedSource;
    check(unsavedCheckpoints.size() == 1 && unsavedStore.read(unsavedCheckpoints.first(), &unsavedSnapshot, &unsavedSource) &&
          unsavedSource.isEmpty() && unsavedSnapshot.pages.size() == 3,
          "crash checkpoint identifies an unsaved notebook and preserves its page order");
    QProcess unsavedRecovery;
    unsavedRecovery.setProcessChannelMode(QProcess::MergedChannels);
    unsavedRecovery.setProcessEnvironment(unsavedEnv);
    unsavedRecovery.setProgram(QCoreApplication::applicationFilePath());
    unsavedRecovery.setArguments({"--recover-unsaved", recoveredUnsavedPath});
    unsavedRecovery.start();
    check(unsavedRecovery.waitForStarted(), "unsaved notebook recovery opens in a fresh process");
    QByteArray unsavedRecoveryOutput;
    QElapsedTimer unsavedRecoveryDeadline; unsavedRecoveryDeadline.start();
    while (!unsavedRecoveryOutput.contains("RECOVERED_READY") && unsavedRecoveryDeadline.elapsed() < 15000 && unsavedRecovery.state() != QProcess::NotRunning) {
        if (unsavedRecovery.canReadLine()) unsavedRecoveryOutput += unsavedRecovery.readLine();
        else unsavedRecovery.waitForReadyRead(500);
    }
    unsavedRecoveryOutput += unsavedRecovery.readAllStandardOutput();
    check(unsavedRecoveryOutput.contains("RECOVERED_READY") && unsavedRecovery.waitForFinished(5000) &&
          unsavedRecovery.exitCode() == 0 && QFileInfo::exists(recoveredUnsavedPath),
          "unsaved notebook remains editable and can be saved through the normal UI after recovery");

    QFile recoveredFile(recoveredUnsavedPath);
    check(recoveredFile.open(QIODevice::ReadOnly) && unsavedSnapshot.annotations.size() == 2 &&
          QJsonDocument::fromJson(recoveredFile.readAll()).object()["annotations"] == unsavedSnapshot.toJson()["annotations"],
          "saving a recovered untitled notebook preserves its original discussion");
    QProcess discard;
    discard.setProcessChannelMode(QProcess::MergedChannels);
    discard.setProcessEnvironment(env);
    discard.setProgram(QCoreApplication::applicationFilePath());
    discard.setArguments({"--discard"});
    discard.start();
    check(discard.waitForStarted() && discard.waitForFinished(10000), "discard flow runs in its own UI process");
    check(discard.exitCode() == 0 && discard.readAllStandardOutput().contains("DISCARD_OK"),
          "explicit discard removes its own recovery checkpoint without recreating it on close");
    return 0;
}
