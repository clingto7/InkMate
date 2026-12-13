#define main prototype_entry
#include "../main.cpp"
#include "../recovery.h"
#undef main
#include "../paperdialog.h"
#include <QSignalBlocker>

#include <QtTest>
#include <QNetworkReply>
#include <QTcpServer>
#include <QTcpSocket>
#include <QNetworkProxy>
#include <stdexcept>
#include <QTemporaryDir>
#include <QFileDialog>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <limits>

static void verify(bool test, const char *message) {
    if (!test) throw std::runtime_error(message);
    qInfo().noquote() << message;
}

static int verifyViewNavigation(QApplication &app) {
    Desk desk; desk.show(); app.processEvents();
    auto *view=desk.findChild<QScrollArea*>("pagesScrollArea");
    Paper *first=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if((first=dynamic_cast<Paper*>(widget))) break;
    verify(view && first,"navigation verifier opens the notebook scroll view");
    auto trigger=[&](const QString &name){for(auto *action:desk.findChildren<QAction*>())if(action->text()==name){action->trigger();app.processEvents();return;}throw std::runtime_error("navigation action missing");};
    first->paperStyle="grid"; first->gridSpacing=5;
    first->ruledSpacing=10; first->ruledWidth=.4; first->ruledLength=145;
    trigger("添加下一页");
    Paper *second=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if(auto *page=dynamic_cast<Paper*>(widget);page && page!=first) second=page;
    verify(second && second->paperStyle=="grid" && second->gridSpacing==5 &&
           second->ruledSpacing==10 && second->ruledWidth==.4 && second->ruledLength==145 &&
           second->pageMillimeters==first->pageMillimeters && second->strokes.isEmpty(),
           "append inherits the preceding paper settings without its strokes");
    second->pageMillimeters={210,297};
    desk.findChild<QAction*>("fitPage")->trigger(); app.processEvents();
    verify(view->verticalScrollBar()->value()>0 && second->height()<=view->viewport()->height(),
           "fit-page keeps portrait second page visible using its full dimensions");
    const QRectF area=second->inkArea();
    const QPoint local(qRound(area.left()+area.width()*.5),qRound(area.top()+area.height()*.5));
    const QPointF normalized((local.x()-area.left())/area.width(),(local.y()-area.top())/area.height());
    const QPoint globalBefore=second->mapToGlobal(local);
    QWheelEvent wheel(QPointF(local),QPointF(globalBefore),{}, {0,120},Qt::NoButton,Qt::ControlModifier,Qt::ScrollUpdate,false);
    QApplication::sendEvent(second,&wheel); app.processEvents();
    const QRectF afterArea=second->inkArea();
    const QPoint globalAfter=second->mapToGlobal(QPoint(qRound(afterArea.left()+normalized.x()*afterArea.width()),qRound(afterArea.top()+normalized.y()*afterArea.height())));
    verify(wheel.isAccepted() && QLineF(globalBefore,globalAfter).length()<4 && second->strokes.isEmpty(),
           "paper-targeted wheel zoom preserves ink anchor without a stray stroke");
    QKeyEvent spaceDown(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);
    QApplication::sendEvent(second,&spaceDown);
    const QPoint start=second->rect().center();
    QTest::mousePress(second,Qt::LeftButton,{},start);
    QTest::mouseMove(second,start+QPoint(24,18));
    QTest::mouseRelease(second,Qt::LeftButton,{},start+QPoint(24,18));
    QKeyEvent spaceUp(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);
    QApplication::sendEvent(second,&spaceUp); app.processEvents();
    const QRectF ink=second->inkArea();
    const QPoint a(qRound(ink.left()+ink.width()*.4),qRound(ink.top()+ink.height()*.5)),b=a+QPoint(12,5);
    QTest::mousePress(second,Qt::LeftButton,{},a); QTest::mouseMove(second,b); QTest::mouseRelease(second,Qt::LeftButton,{},b); app.processEvents();
    verify(second->strokes.size()==1 && second->strokes.first().samples.size()>=2,
           "first pen stroke after paper-targeted space drag is complete");
    first->pageMillimeters={297,210};
    second->pageMillimeters={210,297};
    first->tool=second->tool=Tool::Pen;
    first->brushAppearance=second->brushAppearance=BrushAppearance{};
    first->setStrokes({Stroke{11,Tool::Pen,{{{.23,.31},1,.4,{},Qt::LeftButton}},BrushAppearance{}}});
    second->setStrokes({Stroke{22,Tool::Pen,{{{.67,.42},2,.8,{},Qt::LeftButton}},BrushAppearance{}}});
    desk.findChild<QAction*>("fitPage")->trigger(); app.processEvents();
    const auto savedPageOneId=first->property("pageId").toString();
    const auto savedPageTwoId=second->property("pageId").toString();
    const auto beforePageOne=first->strokes.first().samples.first().page;
    const auto beforePageTwo=second->strokes.first().samples.first().page;
    const auto beforeSizeOne=first->pageMillimeters;
    const auto beforeSizeTwo=second->pageMillimeters;
    const auto anchorArea=second->inkArea();
    const QPoint anchorLocal(qRound(anchorArea.left()+anchorArea.width()*.5),qRound(anchorArea.top()+anchorArea.height()*.5));
    const QPoint anchorGlobal=second->mapToGlobal(anchorLocal);
    QWheelEvent saveZoom(QPointF(anchorLocal),QPointF(anchorGlobal),{}, {0,120},Qt::NoButton,Qt::ControlModifier,Qt::ScrollUpdate,false);
    QApplication::sendEvent(second,&saveZoom); app.processEvents();
    QKeyEvent panSpaceDown(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier); QApplication::sendEvent(second,&panSpaceDown);
    const QPoint panStart=second->rect().center();
    QTest::mousePress(second,Qt::LeftButton,{},panStart); QTest::mouseMove(second,panStart+QPoint(17,11));
    QTest::mouseRelease(second,Qt::LeftButton,{},panStart+QPoint(17,11));
    QKeyEvent panSpaceUp(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier); QApplication::sendEvent(second,&panSpaceUp);
    desk.findChild<QAction*>("fitPage")->trigger(); app.processEvents();
    const QString roundTripPath=QDir::temp().filePath("inkmate-view-roundtrip-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".inkmate");
    auto answerFileDialog=[&](const QString &actionName,const QString &path,bool discard){
        bool selected=false,answered=false,dialogSeen=false; QElapsedTimer deadline; deadline.start(); QTimer poll; poll.setInterval(10);
        QObject::connect(&poll,&QTimer::timeout,[&]{
            QWidget *modal=QApplication::activeModalWidget();
            if(deadline.elapsed()>5000){if(modal)modal->close();poll.stop();return;}
            if(discard && !answered) if(auto *box=qobject_cast<QMessageBox*>(modal)){answered=true;box->button(QMessageBox::Discard)->click();return;}
            if(auto *file=qobject_cast<QFileDialog*>(modal)){
                dialogSeen=true;file->setDirectory(QFileInfo(path).absolutePath());
                for(auto *edit:file->findChildren<QLineEdit*>()) edit->setText(path);
                file->selectFile(path);
                const auto chosen=file->selectedFiles();
                if(!chosen.isEmpty() && QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath())==QDir::cleanPath(QFileInfo(path).absoluteFilePath())){
                    selected=true;static_cast<QDialog*>(file)->accept();
                }
            }
        });
        poll.start();trigger(actionName);poll.stop();
        verify(dialogSeen,"save/open menu action displayed the native file dialog");
        return selected;
    };
    verify(answerFileDialog("保存笔记…",roundTripPath,false) && QFileInfo::exists(roundTripPath),
           "navigation workflow saves zoomed and panned pages through the normal menu");
    const auto extraInk=second->inkArea();
    const QPoint extraStart(qRound(extraInk.left()+extraInk.width()*.8),qRound(extraInk.top()+extraInk.height()*.8));
    QTest::mousePress(second,Qt::LeftButton,{},extraStart);
    QTest::mouseMove(second,extraStart+QPoint(10,6));
    QTest::mouseRelease(second,Qt::LeftButton,{},extraStart+QPoint(10,6)); app.processEvents();
    verify(answerFileDialog("打开笔记…",roundTripPath,true),"navigation workflow reopens the saved notebook through the normal menu");
    Paper *reopenedFirst=nullptr,*reopenedSecond=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if(auto *page=dynamic_cast<Paper*>(widget)){
        if(page->property("pageId").toString()==savedPageOneId) reopenedFirst=page;
        if(page->property("pageId").toString()==savedPageTwoId) reopenedSecond=page;
    }
    verify(reopenedFirst && reopenedSecond && reopenedFirst->pageMillimeters==beforeSizeOne && reopenedSecond->pageMillimeters==beforeSizeTwo,
           "save and reopen preserve mixed page dimensions and page identity after view changes");
    verify(reopenedFirst->strokes.size()==1 && reopenedSecond->strokes.size()==1 &&
           reopenedFirst->strokes.first().samples.first().page==beforePageOne &&
           reopenedSecond->strokes.first().samples.first().page==beforePageTwo,
           "save and reopen preserve normalized ink coordinates on their original pages");
    auto *margin=desk.findChild<QWidget*>("notebookPages");
    desk.findChild<QAction*>("fitPage")->trigger();
    app.processEvents();
    view->ensureWidgetVisible(reopenedSecond,0,0);
    const auto paperBounds=reopenedSecond->inkArea();
    const QPointF edge=reopenedSecond->mapToGlobal(QPointF(paperBounds.left(),paperBounds.center().y()));
    const auto startCount=reopenedSecond->strokes.size();
    QPointingDevice penDevice("margin pen",77,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                              QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
    auto sendMargin=[&](QEvent::Type type, int offset) {
        const auto global=edge+QPointF(offset,0);
        const auto button=type==QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton;
        const auto buttons=type==QEvent::TabletRelease ? Qt::NoButton : Qt::LeftButton;
        QTabletEvent event(type,&penDevice,margin->mapFromGlobal(global),global,.65,0,0,0,0,0,{},button,buttons);
        QApplication::sendEvent(margin,&event);
    };
    sendMargin(QEvent::TabletPress,-8);
    sendMargin(QEvent::TabletRelease,-4);
    verify(reopenedSecond->strokes.size()==startCount,"margin-only tablet contact leaves no ink");
    sendMargin(QEvent::TabletPress,-8);
    sendMargin(QEvent::TabletMove,8);
    sendMargin(QEvent::TabletRelease,32);
    verify(reopenedSecond->strokes.size()==startCount+1 &&
           qAbs(reopenedSecond->strokes.last().samples.first().page.x())<.001 &&
           reopenedSecond->strokes.last().samples.last().page.x()>0 &&
           reopenedSecond->strokes.last().samples.last().pressure==.65,
           "tablet drag from the notebook margin starts at the page boundary and retains pressure");
    QFile::remove(roundTripPath);
    return 0;
}

static Paper *firstCanvas(Desk &desk) {
    for (auto *w : desk.findChildren<QWidget*>())
        if (auto *canvas=dynamic_cast<Paper*>(w)) return canvas;
    throw std::runtime_error("missing canvas");
}

static void testGesture(Paper *p, Tool tool, QPoint offset = {}) {
    p->tool = tool;
    const auto start = p->inkArea().center().toPoint() + offset;
    QTest::mousePress(p, Qt::LeftButton, {}, start);
    if (tool == Tool::Lasso) {
        for (auto delta : {QPoint(60,0), QPoint(60,60), QPoint(0,60)})
            QTest::mouseMove(p, start+delta);
    }
    QTest::mouseRelease(p, Qt::LeftButton, {}, tool == Tool::Lasso ? start : start+QPoint(20,10));
}

static void correctSign(Desk &desk) {
    QTimer::singleShot(0, &desk, []{
        auto *dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        if (dialog) { dialog->setTextValue("a-b"); dialog->accept(); }
    });
    desk.findChild<QPushButton*>("correctTutor")->click();
}

static void verifyTransport() {
    QTcpServer server;
    verify(server.listen(QHostAddress::LocalHost, 0), "loopback tutor server starts");
    const auto proxy = QNetworkProxy::applicationProxy();
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    qputenv("INKMATE_BACKEND_URL", "http://127.0.0.1:" + QByteArray::number(server.serverPort()));
    auto book=Notebook::create();
    Paper canvas;
    canvas.setProperty("pageId",book.pages.first().id);
    testGesture(&canvas,Tool::Pen);
    book.pages.first().strokes=canvas.strokes;
    Annotation note;
    note.anchorId=QUuid::createUuid().toString(QUuid::WithoutBraces);
    note.pageId=book.pages.first().id;
    note.strokeIds={canvas.strokes.first().id};
    note.anchorHash=Annotation::geometryHash(canvas.strokes,note.strokeIds);
    note.draft="not sent";
    book.annotations.append(note);
    auto &a=book.annotations.first();
    TutorScheduler tutor(book);
    QByteArray request;
    bool drop=false;
    QObject::connect(&server,&QTcpServer::newConnection,&server,[&]{
        auto *socket=server.nextPendingConnection();
        QObject::connect(socket,&QTcpSocket::readyRead,&server,[&,socket]{
            request+=socket->readAll();
            int split=request.indexOf("\r\n\r\n");
            if (split<0) return;
            const auto body=QJsonDocument::fromJson(request.mid(split+4)).object();
            if (body.isEmpty()) return;
            if (drop) { socket->abort(); return; }
            auto reply=body;
            reply["hint"]="transport OK";
            auto bytes=QJsonDocument(reply).toJson(QJsonDocument::Compact);
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+
                          QByteArray::number(bytes.size())+"\r\n\r\n"+bytes);
            socket->disconnectFromHost();
        });
    });
    tutor.request(a,canvas,{}, {},true);
    verify(QTest::qWaitFor([&]{return !tutor.busy(a);},5000) && a.hint=="transport OK" &&
           request.startsWith("POST /api/v1/tutor/margin-note ") && !request.contains("not sent") &&
           !request.contains("draft") && !request.contains("trial"), "HTTP hint excludes unsent drafts and trial metadata");
    request.clear();
    drop=true;
    tutor.request(a,canvas,{},"why");
    verify(QTest::qWaitFor([&]{return !tutor.busy(a);},5000) && a.draft=="why" && a.retryQuestion &&
           request.startsWith("POST /api/v1/tutor/discuss "), "socket disconnect leaves the question retryable");
    qunsetenv("INKMATE_BACKEND_URL");
    QNetworkProxy::setApplicationProxy(proxy);
}

static int verifyTutor(QApplication &app) {
    verifyTransport();
    struct Call { QJsonObject body; TutorScheduler::Completion done; };
    QList<Call> calls;
    Desk desk([&](QString,QJsonObject body,TutorScheduler::Completion done){ calls.append({body,done}); });
    desk.show(); app.processEvents();
    auto *canvas=firstCanvas(desk);
    auto *hint=desk.findChild<QLabel*>("tutorHint");
    auto *retry=desk.findChild<QPushButton*>("retryTutor");
    auto trigger=[&](QString label){
        for (auto *a : desk.findChildren<QAction*>()) if (a->text()==label) { a->trigger(); app.processEvents(); return; }
        throw std::runtime_error("missing page action");
    };
    auto answer=[&](int i,QString text){
        auto result=calls.at(i).body;
        result["hint"]=text;
        result["reply"]=text;
        calls.at(i).done(result);
    };
    testGesture(canvas,Tool::Pen);
    testGesture(canvas,Tool::Lasso,{-10,-10});
    verify(calls.size()==1 && calls.first().body["requestVersion"]==1, "lasso starts one anchored request");
    correctSign(desk);
    verify(calls.size()==2 && calls[1].body["requestVersion"]==2 &&
           calls[1].body["anchorHash"]==calls[0].body["anchorHash"] && calls[1].body["correctedText"]=="a-b",
           "transcription correction advances version without changing the geometry");
    trigger("添加下一页");
    answer(1,"corrected hint");
    verify(!hint->isVisible() && desk.findChild<QLabel*>("tutorNotice")->text().contains("第 1 页"),
           "off-page completion notifies without displaying a note on page two");
    trigger("上一页");
    answer(0,"obsolete hint");
    verify(hint->isVisible() && hint->text().contains("corrected hint") && !hint->text().contains("obsolete"),
           "old response cannot replace the corrected original-page hint");
    correctSign(desk);
    canvas->undo();
    answer(2,"old ink");
    verify(retry->isVisible() && hint->text().contains("基于旧笔迹") && hint->text().contains("old ink"),
           "missing stroke preserves the old answer with a stale marker");
    testGesture(canvas,Tool::Pen,{1,2});
    retry->click();
    verify(calls.size()==4 && calls[3].body["strokeIds"]!=calls[2].body["strokeIds"] &&
           calls[3].body["anchorHash"]!=calls[2].body["anchorHash"] && calls[3].body["requestVersion"]==4,
           "one-click review targets rewritten ink");
    answer(3,"new ink");
    desk.findChild<QPushButton*>("ask")->click();
    auto *input=desk.findChild<QWidget*>("thread")->findChild<QLineEdit*>();
    QTest::keyClicks(input,"why");
    QTest::keyClick(input,Qt::Key_Return);
    verify(calls.size()==5 && calls[4].body["question"]=="why", "follow-up sent");
    calls[4].done({});
    verify(input->text()=="why" && retry->isVisible() && hint->text().contains("待重试"),
           "dropped connection preserves unsent draft");
    retry->click();
    verify(calls.size()==6 && calls[5].body["requestVersion"]==6 && calls[5].body["question"]=="why",
           "explicit retry increments version and sends the same question");
    answer(5,"new answer");
    verify(input->text().isEmpty() && desk.findChild<QTextEdit*>()->toPlainText().contains("new answer"),
           "successful response commits the conversation and clears the sent draft");
    // Counterexample: erasing an already-anchored stroke keeps the card open with stale indicator.
    testGesture(canvas, Tool::Eraser, {1, 2});
    verify(hint->isVisible() && hint->text().contains("基于旧笔迹") && retry->isVisible(),
           "erasing anchored stroke immediately preserves the stale margin note card");
    // Direct PDF-region lasso (no handwritten strokes) creates a region-anchored tutor request.
    canvas->sourcePagePng = QByteArray("PNG");
    desk.findChild<QAction*>("shortcut_lasso")->trigger();
    const auto pdfArea = canvas->inkArea();
    const QPoint p0 = pdfArea.center().toPoint();
    QTest::mousePress(canvas, Qt::LeftButton, {}, p0);
    QTest::mouseMove(canvas, p0 + QPoint(50, 0), 2);
    QTest::mouseMove(canvas, p0 + QPoint(50, 35), 2);
    QTest::mouseMove(canvas, p0 + QPoint(0, 35), 2);
    QTest::mouseRelease(canvas, Qt::LeftButton, {}, p0 + QPoint(0, 35));
    app.processEvents();
    verify(calls.size() == 7 && calls[6].body["strokeIds"].toArray().isEmpty() &&
           !calls[6].body["cropImageBase64"].toString().isEmpty(),
           "lasso on empty PDF region sends stroke-free crop request");
    return 0;
}

static int verifyTrial(QApplication &app) {
    QTemporaryDir tmp;
    TrialLog log;
    log.observe(TrialLog::Undo);
    verify(QDir(tmp.path()).entryList(QDir::Files).isEmpty(), "disabled logger creates no file");
    verify(log.start(tmp.path()), "local JSONL can be created");
    log.observe(TrialLog::Erase,{.1,.2,.1,.1});
    log.observe(TrialLog::PenUp,{.8,.8,.1,.1});
    log.observe(TrialLog::PenDown);
    log.observe(TrialLog::PenUp,{.15,.22,.02,.02});
    log.stop();
    log.observe(TrialLog::Correction);
    QFile file(log.path());
    verify(file.open(QIODevice::ReadOnly), "trial file readable");
    QStringList events;
    while (!file.atEnd()) {
        auto row=QJsonDocument::fromJson(file.readLine()).object();
        events.append(row["event"].toString());
        verify(row["timestamp"].isString() && row.size()==(events.last()=="pause"?3:2),
               "only timestamp, event and optional pause duration are recorded");
    }
    verify(events==QStringList{"erase","pause","rewrite"}, "only same-area rewriting is classified, stop is immediate");
    QStandardPaths::setTestModeEnabled(true);
    app.setApplicationName("inkmate-trial-"+QUuid::createUuid().toString(QUuid::WithoutBraces));
    const auto root=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir logs(root+"/trials");
    Desk desk;
    desk.show(); app.processEvents();
    auto *toggle=desk.findChild<QAction*>("trialLog");
    auto *indicator=desk.findChild<QLabel*>("trialIndicator");
    auto *canvas=firstCanvas(desk);
    testGesture(canvas,Tool::Pen);
    verify(!toggle->isChecked() && !indicator->isVisible() && !logs.exists(), "trial recording defaults to off");
    QTimer::singleShot(0,&desk,[]{
        if (auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->button(QMessageBox::Yes)->click();
    });
    toggle->trigger();
    verify(indicator->isVisible() && toggle->isChecked(), "explicit opt-in displays recording indicator");
    testGesture(canvas,Tool::Pen);
    testGesture(canvas,Tool::Pen);
    testGesture(canvas,Tool::Eraser);
    testGesture(canvas,Tool::Pen);
    canvas->undo();
    testGesture(canvas,Tool::Pen);
    testGesture(canvas,Tool::Lasso,{-10,-10});
    correctSign(desk);
    desk.findChild<QPushButton*>("markUnderstood")->click();
    toggle->trigger();
    const auto files=logs.entryList({"*.jsonl"}, QDir::Files);
    auto *exportBtn = desk.findChild<QPushButton*>("exportTrialButton");
    verify(!indicator->isVisible() && files.size()==1 && exportBtn && exportBtn->isVisible(),
           "stopping hides indicator, closes one local stream, and reveals export button");
    QFile recording(logs.filePath(files.first()));
    verify(recording.open(QIODevice::ReadOnly), "recording readable");
    const auto size=recording.size();
    QSet<QString> seen;
    while (!recording.atEnd()) {
        const auto row=QJsonDocument::fromJson(recording.readLine()).object();
        seen.insert(row["event"].toString());
        verify(!row.contains("pageId") && !row.contains("text") && !row.contains("strokeIds"), "no notebook data logged");
    }
    verify(seen==QSet<QString>{"pause","erase","rewrite","undo","lasso","correction","understood"},
           "desktop actions record all six trial categories");
    testGesture(canvas,Tool::Pen);
    canvas->undo();
    verify(recording.size()==size,"writing and undo after switch-off append nothing");
    recording.close();
    recording.remove();
    QDir().rmdir(logs.absolutePath());
    QDir().rmdir(root);
    return 0;
}

#include "tutor_card.h"

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    qunsetenv("INKMATE_BACKEND_URL");
    app.setOrganizationName("InkMate"); app.setApplicationName("InkMate brush regression");
    QTemporaryDir settingsDir;
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,settingsDir.path());
    QTemporaryDir recoveryDir;
    verify(recoveryDir.isValid(), "navigation recovery directory is isolated");
    qputenv("INKMATE_RECOVERY_DIR", QDir(recoveryDir.path()).filePath("recovery").toLocal8Bit());
    if(argc>1 && QByteArray(argv[1])=="--verify-view-navigation") return verifyViewNavigation(app);
    if (app.arguments().contains("--verify-card") || app.arguments().contains("--verify-card-http")) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settingsDir.path());
        return verifyCard(app,app.arguments().contains("--verify-card-http"));
    }
    if (app.arguments().contains("--verify-tutor")) return verifyTutor(app);
    if (app.arguments().contains("--verify-trial")) return verifyTrial(app);
    auto blankNotebook=Notebook::create();
    verify(blankNotebook.pages.size()==1 && blankNotebook.pages[0].millimeters==QSizeF(297,210),
           "new portable notebook defaults to one A4 landscape page");
    const QString stablePageId=blankNotebook.pages.first().id;
    Stroke portableStroke{1,Tool::Pen,{{{.25,.75},123,std::optional<qreal>(.6),{3,-2},Qt::LeftButton}}};
    blankNotebook.pages[0].strokes.append(portableStroke);
    auto portableCopy=Notebook::fromJson(blankNotebook.toJson());
    verify(portableCopy && portableCopy->pages.first().id==stablePageId && portableCopy->pages.first().strokes.first().samples.first().page==QPointF(.25,.75),
           "versioned notebook round trip preserves page identity and normalized ink");
    auto legacyJson=blankNotebook.toJson();
    auto legacyPageObject=legacyJson.value("pages").toArray().first().toObject();
    legacyPageObject.insert("strokes",QJsonArray{QJsonObject{{"id",9},{"tool","pen"},{"samples",QJsonArray{QJsonObject{{"x",.2},{"y",.3}}}}}});
    QJsonArray legacyPages{legacyPageObject}; legacyJson.insert("pages",legacyPages);
    auto legacyNotebook=Notebook::fromJson(legacyJson);
    verify(legacyNotebook && legacyNotebook->pages.first().strokes.first().brush.color==QColor("#243e3c"),
           "legacy notebooks without brush fields use the compatible default appearance");
    auto unsupported=blankNotebook.toJson(); unsupported.insert("version",99);
    verify(!Notebook::fromJson(unsupported), "unsupported notebook versions are rejected");
    QTemporaryDir recoveryStoreDir;
    qputenv("INKMATE_RECOVERY_DIR", recoveryStoreDir.path().toLocal8Bit());
    RecoveryStore recovery(recoveryStoreDir.path());
    const QString checkpoint = recovery.checkpointPath(blankNotebook.id, "session-a");
    auto activeSession = recovery.acquire(checkpoint);
    verify(recovery.write(checkpoint, blankNotebook, *activeSession, "/tmp/saved.inkmate"), "recovery checkpoint is written atomically");
    const QString secondCheckpoint = recovery.checkpointPath(blankNotebook.id, "session-b");
    auto secondSession = recovery.acquire(secondCheckpoint);
    verify(recovery.write(secondCheckpoint, blankNotebook, *secondSession, "/tmp/other.inkmate"), "a second live session writes to its own checkpoint");
    verify(!recovery.write(checkpoint, blankNotebook, *secondSession, "/tmp/overwrite.inkmate"),
           "a different live session cannot overwrite an existing checkpoint");
    verify(recovery.pending().isEmpty(), "checkpoints owned by two live sessions are hidden from recovery");
    activeSession.reset();
    verify(recovery.pending() == QStringList{checkpoint}, "only the terminated session checkpoint becomes recoverable");
    auto recoveryClaim = recovery.acquire(checkpoint);
    verify(bool(recoveryClaim) && !recovery.acquire(checkpoint), "only one process can claim a recovery checkpoint");
    verify(!recovery.remove(secondCheckpoint, *recoveryClaim), "a recovery claim cannot delete a different session checkpoint");
    Notebook recovered; QString recoveredSource;
    verify(recovery.read(checkpoint, &recovered, &recoveredSource) && recoveredSource == "/tmp/saved.inkmate",
           "recovery checkpoint is readable and retains its saved notebook destination");
    verify(recovered.pages.size() == 1 && recovered.id == blankNotebook.id,
           "recovery checkpoint round trip preserves notebook identity and page order");
    verify(recovery.remove(checkpoint, *recoveryClaim) && QFileInfo::exists(secondCheckpoint),
           "discard removes only the checkpoint owned by its claim");
    const QString fixturePath=QStringLiteral(INKMATE_TEST_FIXTURE_DIR)+"/paper-settings.inkmate";
    QFile reopenedFixture(fixturePath); verify(reopenedFixture.open(QIODevice::ReadOnly), "portable notebook fixture can be opened as a file");
    auto portableConfigured=Notebook::fromJson(QJsonDocument::fromJson(reopenedFixture.readAll()).object());
    verify(portableConfigured && portableConfigured->pages.size()==2 && portableConfigured->pages[0].millimeters==QSizeF(210,297) &&
           portableConfigured->pages[0].paper=="ruled" && portableConfigured->pages[0].ruledSpacing==9 &&
           portableConfigured->pages[0].ruledWidth==.35 && portableConfigured->pages[0].ruledLength==170 &&
           portableConfigured->pages[1].paper=="grid" && portableConfigured->pages[1].gridSpacing==5 &&
           portableConfigured->pages[0].strokes.first().samples.first().page==QPointF(.25,.75),
           "portable notebook readback preserves independent per-page paper settings and normalized ink");
    Paper rendered; rendered.resize(720,760); rendered.pageMillimeters=portableConfigured->pages[0].millimeters;
    rendered.paperStyle=portableConfigured->pages[0].paper;rendered.ruledSpacing=portableConfigured->pages[0].ruledSpacing;
    rendered.ruledWidth=portableConfigured->pages[0].ruledWidth;rendered.ruledLength=portableConfigured->pages[0].ruledLength;
    rendered.show();app.processEvents();const QRectF ruledInk=rendered.inkArea();const QImage ruledImage=rendered.grab().toImage();
    const int ruledY=qRound(ruledInk.top()+rendered.ruledSpacing*ruledInk.height()/rendered.pageMillimeters.height());
    const int ruledX=qRound(ruledInk.left()+rendered.ruledLength*ruledInk.width()/rendered.pageMillimeters.width());
    verify(ruledImage.pixelColor(qRound(ruledInk.left()+20),ruledY)!=QColor("#fffdf8") &&
           ruledImage.pixelColor(ruledX+4,ruledY)==QColor("#fffdf8"),
           "reopened ruled page renders measured spacing and configured line length");
    PaperDialog defaultPaper(NotebookPage{});
    verify(defaultPaper.configuredPage().ruledLength==FullPaperWidth, "new paper defaults to full-width ruling");
    rendered.ruledLength=FullPaperWidth;
    const auto fullImage=rendered.grab().toImage();
    verify(fullImage.pixelColor(qRound(ruledInk.right())-2,ruledY)!=QColor("#fffdf8"),
           "full-width ruling reaches the right paper edge");
    QImage exported(600,400,QImage::Format_RGB32);
    QPainter exportPainter(&exported);
    rendered.pageMillimeters={300,200}; rendered.ruledSpacing=10; rendered.ruledWidth=1;
    rendered.paintForExport(exportPainter,exported.rect()); exportPainter.end();
    verify(exported.pixelColor(598,20)!=QColor("#fffdf8"), "exported ruling reaches the right paper edge");
    verify(portableCopy->pages.first().ruledLength==FullPaperWidth, "full-width mode survives save and reopen");
    rendered.gridSpacing=0;rendered.paperStyle="grid";rendered.update();app.processEvents();rendered.grab();
    rendered.gridSpacing=1e-300;rendered.update();app.processEvents();rendered.grab();
    rendered.gridSpacing=std::numeric_limits<qreal>::infinity();rendered.update();app.processEvents();rendered.grab();
    rendered.paperStyle="ruled";rendered.ruledSpacing=std::numeric_limits<qreal>::quiet_NaN();
    rendered.update();app.processEvents();rendered.grab();
    verify(true,"grid and ruled rendering safely skips zero, tiny, and non-finite spacing");
    NotebookPage legacyPage;legacyPage.id="legacy";const auto legacyObject=QJsonObject{{"format","inkmate-notebook"},{"version",1},{"id","legacy-notebook"},{"title","old"},
        {"pages",QJsonArray{QJsonObject{{"id","legacy"},{"widthMm",297},{"heightMm",210},{"paper","ruled"},{"gridSpacingMm",11},{"strokes",QJsonArray{}}}}}};
    auto legacyRead=Notebook::fromJson(legacyObject);
    verify(legacyRead && legacyRead->pages.first().ruledSpacing==11 && legacyRead->pages.first().ruledWidth==.3,
           "older notebooks without paper details remain readable with legacy spacing");
    NotebookPage a4Page; a4Page.millimeters={297,210};
    PaperDialog a4Dialog(a4Page);
    verify(a4Dialog.findChild<QComboBox*>("paperPreset")->currentText()=="A4",
           "A4 landscape selects the A4 preset on dialog open");
    auto *presetControl=a4Dialog.findChild<QComboBox*>("paperPreset");
    auto *orientationControl=a4Dialog.findChild<QComboBox*>("paperOrientation");
    auto *widthControl=a4Dialog.findChild<QDoubleSpinBox*>("paperWidthMm");
    auto *heightControl=a4Dialog.findChild<QDoubleSpinBox*>("paperHeightMm");
    widthControl->setValue(210);heightControl->setValue(297);
    verify(orientationControl->currentIndex()==0 && presetControl->currentText()=="A4",
           "manual dimension edits update matching preset and orientation without swapping unexpectedly");
    orientationControl->setCurrentIndex(1);
    verify(widthControl->value()==297 && heightControl->value()==210,
           "explicit orientation change swaps dimensions once");
    Desk desk;
    desk.show();
    app.processEvents();

    Paper *paper = nullptr;
    for (auto *widget : desk.findChildren<QWidget *>()) {
        if ((paper = dynamic_cast<Paper *>(widget))) break;
    }
    verify(paper != nullptr, "desktop window exposes a writing canvas");
    verify(paper->strokes.isEmpty(), "new independent notebook starts with a blank page");
    auto *view = desk.findChild<QScrollArea *>("pagesScrollArea");
    verify(view, "notebook pages remain in a vertical scroll view");
    // Explicit regression fixture: the OCR and lasso baseline uses a known handwritten sample.
    const QList<QPolygonF> demo = {{{.13,.22},{.145,.25},{.16,.22}},{{.16,.22},{.14,.28},{.13,.285}},
        {{.19,.233},{.225,.233}},{{.19,.249},{.225,.249}},{{.253,.222},{.283,.258}},{{.282,.222},{.251,.26}}};
    QList<Stroke> fixture; int fixtureId=1;
    for(const auto &line:demo) { Stroke s{fixtureId++,Tool::Pen,{}}; for(auto p:line) s.samples.append({p,quint64(s.samples.size()*12),{},{},Qt::NoButton}); fixture.append(s); }
    paper->setStrokes(fixture); if(paper->inkChanged) paper->inkChanged(); app.processEvents();

    auto button = [&](const QString &label) {
        for (auto *candidate : desk.findChildren<QPushButton *>())
            if (candidate->text() == label) return candidate;
        throw std::runtime_error("expected button is missing");
    };
    auto chooseTool = [&](const QString &label) {
        for (auto *action : desk.findChildren<QAction *>()) {
            if (action->text() == label) {
                action->trigger();
                app.processEvents();
                return;
            }
        }
        throw std::runtime_error("expected tool action is missing");
    };
    auto triggerAction = [&](const QString &label) {
        for (auto *action : desk.findChildren<QAction *>()) {
            if (action->text() == label) {
                action->trigger();
                app.processEvents();
                return;
            }
        }
        throw std::runtime_error("expected action is missing");
    };
    auto gesture = [&](std::initializer_list<QPointF> points) {
        QPoint end;
        bool first = true;
        for (const auto point : points) {
            const auto area = paper->inkArea();
            end = QPoint(qRound(area.x() + point.x() * area.width()),
                         qRound(area.y() + point.y() * area.height()));
            if (first) QTest::mousePress(paper, Qt::LeftButton, {}, end);
            else QTest::mouseMove(paper, end);
            first = false;
        }
        QTest::mouseRelease(paper, Qt::LeftButton, {}, end);
        app.processEvents();
    };

    auto *brushPanelUi=dynamic_cast<BrushPanel*>(desk.findChild<QWidget*>("brushPanel"));
    auto *widthUi=desk.findChild<QDoubleSpinBox*>("brushWidth");
    auto *pressureUi=desk.findChild<QCheckBox*>("brushPressure");
    auto *colorUi=desk.findChild<QPushButton*>("brushColor");
    auto *presetNameUi=desk.findChild<QLineEdit*>("brushPresetName");
    auto *savePresetUi=desk.findChild<QPushButton*>("saveBrushPreset");
    auto *presetsUi=desk.findChild<QComboBox*>("brushPresets");
    verify(brushPanelUi && widthUi && pressureUi && colorUi && presetNameUi && savePresetUi && presetsUi,
           "normal desktop entry displays brush color, width, pressure, and preset controls");
    auto *brushToggle=desk.findChild<QAction*>("toggleBrushPanel");
    auto *toolStatus=desk.findChild<QLabel*>("toolStatus");
    QToolButton *brushToggleButton=nullptr;
    for(auto *toolbar:desk.findChildren<QToolBar*>()) for(auto *button:toolbar->findChildren<QToolButton*>())
        if(button->defaultAction()==brushToggle) brushToggleButton=button;
    verify(brushToggle && toolStatus && !brushPanelUi->isVisible(),
           "brush controls start closed with a visible tool summary");
    verify(brushToggleButton,"toolbar exposes the brush panel toggle through its normal button");
    verify(toolStatus->text().contains("钢笔") && toolStatus->text().contains(brushPanelUi->appearance(Tool::Pen).color.name(QColor::HexRgb)) &&
           toolStatus->text().contains(QString::number(brushPanelUi->appearance(Tool::Pen).width,'f',1)),
           "closed brush panel summary shows current tool, color, and width");
    QTest::mouseClick(brushToggleButton,Qt::LeftButton); app.processEvents();
    const QRect panelOnScreen(brushPanelUi->mapToGlobal(QPoint(0,0)),brushPanelUi->size());
    const QRect inkOnScreen(paper->mapToGlobal(paper->inkArea().topLeft().toPoint()),paper->inkArea().size().toSize());
    verify(brushPanelUi->isVisible() && brushToggle->isChecked() &&
           brushToggle->text().contains("收起") && !panelOnScreen.intersects(inkOnScreen),
           "opening brush controls gives selected feedback and stays clear of the ink area");
    QTest::mouseClick(brushToggleButton,Qt::LeftButton); app.processEvents();
    verify(!brushPanelUi->isVisible() && !brushToggle->isChecked() && brushToggle->text().contains("设置"),
           "closing brush controls gives matching selected feedback");
    auto selectColor=[&](const QColor &color){
        QTimer::singleShot(0,[&]{
            if(auto *dialog=qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
                dialog->setCurrentColor(color); dialog->accept();
            }
        });
        colorUi->click(); app.processEvents();
    };
    selectColor(QColor("#d02070")); widthUi->setValue(5.5); pressureUi->setChecked(false);
    presetNameUi->setText("UI regression pen"); savePresetUi->click();
    presetsUi->setCurrentText("UI regression pen"); app.processEvents();
    chooseTool("钢笔"); gesture({{.68,.7},{.78,.7}});
    verify(paper->strokes.last().brush.color==QColor("#d02070") &&
           qFuzzyCompare(paper->strokes.last().brush.width,5.5) && !paper->strokes.last().brush.pressureSensitive &&
           !paper->strokes.last().samples.first().pressure,
           "mouse writing snapshots the selected pressureless pen appearance");
    verify(toolStatus->text().contains("钢笔") && toolStatus->text().contains("#d02070") && toolStatus->text().contains("5.5"),
           "closed panel summary follows selected pen appearance");
    chooseTool("荧光笔"); selectColor(QColor("#50b8e8"));
    widthUi->setValue(16); pressureUi->setChecked(true); gesture({{.68,.75},{.78,.75}});
    verify(paper->strokes.last().brush.color==QColor("#50b8e8") && paper->strokes.last().brush.width==16 &&
           paper->strokes.last().brush.pressureSensitive,
           "highlighter controls change only the subsequent stroke appearance");
    verify(toolStatus->text().contains("荧光笔") && toolStatus->text().contains("#50b8e8") && toolStatus->text().contains("16.0"),
           "closed panel summary follows selected highlighter appearance");
    chooseTool("荧光笔");
    const auto tabletArea=paper->inkArea();
    const QPoint tabletStart(qRound(tabletArea.left()+.72*tabletArea.width()),qRound(tabletArea.top()+.84*tabletArea.height()));
    const QPoint tabletEnd=tabletStart+QPoint(19,7);
    QPointingDevice strokePen("first stroke stylus",54,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                              QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
    auto tabletStrokeEvent=[&](QEvent::Type type,QPoint point,Qt::MouseButton button,Qt::MouseButtons buttons){
        QTabletEvent event(type,&strokePen,point,paper->mapToGlobal(point),0,0,0,0,.7,0,{},button,buttons);
        QApplication::sendEvent(paper,&event);
    };
    const int strokeCountBeforeTablet=paper->strokes.size();
    tabletStrokeEvent(QEvent::TabletPress,tabletStart,Qt::LeftButton,Qt::LeftButton);
    tabletStrokeEvent(QEvent::TabletMove,tabletEnd,Qt::NoButton,Qt::LeftButton);
    tabletStrokeEvent(QEvent::TabletRelease,tabletEnd,Qt::LeftButton,Qt::NoButton); app.processEvents();
    verify(paper->strokes.size()==strokeCountBeforeTablet+1 && paper->strokes.last().samples.size()>=2 &&
           paper->strokes.last().tool==Tool::Marker,
           "first simulated tablet stroke after tool selection is complete");
    paper->undo();
    verify(paper->strokes.size()==strokeCountBeforeTablet,"tablet tracer stroke is removed before later fixture checks");
    if(argc>1 && QByteArray(argv[1])=="--verify-toolbar") return 0;
    BrushPanel restartedBrushPanel;
    verify(restartedBrushPanel.findChild<QComboBox*>("brushPresets")->findText("UI regression pen")>=0,
           "brush preset remains available in a newly opened settings session");
    QAction *brushPaperAction=nullptr;
    for(auto *action:desk.findChildren<QAction*>()) if(action->objectName()=="paperSettings") brushPaperAction=action;
    bool brushPaperConfigured=false; QTimer brushPaperPoll; brushPaperPoll.setInterval(20);
    QObject::connect(&brushPaperPoll,&QTimer::timeout,[&]{
        auto *dialog=dynamic_cast<PaperDialog*>(desk.findChild<QWidget*>("paperSettingsDialog"));
        if(!dialog || !dialog->isVisible()) return;
        dialog->findChild<QComboBox*>("paperStyle")->setCurrentIndex(
            dialog->findChild<QComboBox*>("paperStyle")->findData("grid"));
        dialog->findChild<QDoubleSpinBox*>("gridSideMm")->setValue(6.5);
        dialog->findChild<QPushButton*>("paperSettingsApply")->click(); brushPaperConfigured=true;
    });
    verify(brushPaperAction!=nullptr,"desktop notebook menu exposes per-page paper settings");
    brushPaperPoll.start(); brushPaperAction->trigger(); brushPaperPoll.stop();
    verify(brushPaperConfigured && paper->paperStyle=="grid" && paper->gridSpacing==6.5,
           "per-page settings are applied before saving the brush notebook");
    QTemporaryDir brushNotebookDir;
    const auto brushNotebookPath=brushNotebookDir.filePath("brush-ui.inkmate");
    auto brushFileAction=[&](const QString &action,const QString &path,bool discard){
        bool answered=false,selected=false;
        QElapsedTimer dialogDeadline; dialogDeadline.start();
        QTimer poll; poll.setInterval(20);
        QObject::connect(&poll,&QTimer::timeout,[&]{
            QWidget *modal=QApplication::activeModalWidget();
            if(dialogDeadline.elapsed()>5000) { if(modal && modal->isVisible()) modal->close(); poll.stop(); return; }
            if(!modal || !modal->isVisible()) return;
            if(discard && !answered) if(auto *box=qobject_cast<QMessageBox*>(modal)) {
                answered=true; box->button(QMessageBox::Discard)->click(); return;
            }
            if(auto *file=qobject_cast<QFileDialog*>(modal)) {
                file->setDirectory(QFileInfo(path).absolutePath());
                for(auto *edit:file->findChildren<QLineEdit*>()) edit->setText(path);
                file->selectFile(path);
                const auto chosen=file->selectedFiles();
                if(!chosen.isEmpty() && QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath())==QDir::cleanPath(QFileInfo(path).absoluteFilePath())) {
                    selected=true; static_cast<QDialog*>(file)->accept();
                }
            }
        });
        poll.start(); triggerAction(action); poll.stop(); return selected;
    };
    verify(brushFileAction("保存笔记…",brushNotebookPath,false) && QFileInfo::exists(brushNotebookPath),
           "normal save entry writes the configured strokes to an inkmate file");
    chooseTool("钢笔"); gesture({{.82,.8},{.86,.8}});
    verify(brushFileAction("打开笔记…",brushNotebookPath,true),
           "normal open entry discards the extra stroke and reopens the saved notebook");
    bool reopenedPen=false,reopenedMarker=false;
    for(const auto &stroke:paper->strokes) {
        if(stroke.brush.color==QColor("#d02070") && qFuzzyCompare(stroke.brush.width,5.5) && !stroke.brush.pressureSensitive) reopenedPen=true;
        if(stroke.brush.color==QColor("#50b8e8") && stroke.brush.width==16 && stroke.brush.pressureSensitive) reopenedMarker=true;
    }
    verify(paper->strokes.size()==8 && reopenedPen && reopenedMarker,
           "desktop save and reopen restores each stroke's independent brush appearance");
    verify(paper->paperStyle=="grid" && paper->gridSpacing==6.5,
           "desktop save and reopen keeps paper appearance alongside brush data");
    brushPanelUi->setTool(Tool::Pen); const auto penSettings=brushPanelUi->appearance(Tool::Pen);
    brushPanelUi->setTool(Tool::Marker); const auto markerSettings=brushPanelUi->appearance(Tool::Marker);
    verify(penSettings.color==QColor("#d02070") && penSettings.width==5.5 && !penSettings.pressureSensitive &&
           markerSettings.color==QColor("#50b8e8") && markerSettings.width==16 && markerSettings.pressureSensitive,
           "pen and highlighter preserve independent settings across tool switches");
    brushPanelUi->setTool(Tool::Pen); selectColor(QColor("#243e3c"));
    widthUi->setValue(2.5); pressureUi->setChecked(true);
    brushPanelUi->setTool(Tool::Marker); selectColor(QColor("#f6c03e"));
    widthUi->setValue(12); pressureUi->setChecked(false);
    brushPanelUi->setTool(Tool::Pen);
    triggerAction("新建笔记");
    verify(paper->paperStyle=="blank" && paper->gridSpacing==8 && paper->strokes.isEmpty(),
           "normal new notebook entry isolates later save and reopen checks");
    paper->setStrokes(fixture); if(paper->inkChanged) paper->inkChanged(); app.processEvents();

    QMenu *palette = nullptr;
    palette = desk.findChild<QMenu *>("notebookMenu");
    verify(palette && palette->actions().contains(desk.findChild<QAction *>("exportPdf")), "side button opens the shared notebook menu with document actions");
    int opens = 0;
    QObject::connect(palette, &QMenu::aboutToShow, [&] { ++opens; });
    const QPoint pos = paper->inkArea().center().toPoint();
    const QPoint global = paper->mapToGlobal(pos);
    QPointingDevice pen("test stylus", 53, QInputDevice::DeviceType::Stylus,
                        QPointingDevice::PointerType::Pen,
                        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                        1, 3);
    auto side = [&](QEvent::Type type) {
        QTabletEvent event(type, &pen, pos, global, 0, 0, 0, 0, 0, 0, {}, Qt::RightButton,
                           type == QEvent::TabletPress ? Qt::RightButton : Qt::NoButton);
        QApplication::sendEvent(paper, &event);
    };
    auto contextMenu = [&](QContextMenuEvent::Reason reason) {
        QContextMenuEvent event(reason, pos, global);
        QApplication::sendEvent(paper, &event);
    };
    side(QEvent::TabletPress);
    contextMenu(QContextMenuEvent::Mouse);
    side(QEvent::TabletPress);
    verify(opens == 0, "barrel press and companion context event wait for release");
    side(QEvent::TabletRelease);
    side(QEvent::TabletRelease);
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 1, "one barrel action opens one palette");
    QTest::mousePress(palette, Qt::MiddleButton);
    verify(!palette->isVisible(), "upper pen button closes the notebook menu");
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 1, "late synthesized event cannot reopen a dismissed palette");
    side(QEvent::TabletPress);
    side(QEvent::TabletRelease);
    verify(opens == 2, "second intentional barrel click opens immediately");
    palette->hide();
    contextMenu(QContextMenuEvent::Keyboard);
    verify(opens == 3, "keyboard menu remains available");
    palette->hide();
    QTest::qWait(QApplication::doubleClickInterval() + 20);
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 4 && paper->strokes.size() == 6, "ordinary mouse menu works without stray strokes");
    palette->hide();

    QLocalSocket subscription;
    subscription.connectToServer("inkmate-context-" + QString::number(QCoreApplication::applicationPid()));
    verify(subscription.waitForConnected(1500), "local context subscription connects");
    QJsonObject latest;
    auto read = [&] {
        QTest::qWait(15);
        while (subscription.canReadLine())
            latest = QJsonDocument::fromJson(subscription.readLine()).object();
        return latest;
    };
    auto settle = [&](int count) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 30000) {
            read();
            if (latest.value("strokes").toArray().size() == count &&
                latest.value("ocr").toObject().value("status") == "current") return;
        }
        throw std::runtime_error("local OCR subscription did not converge");
    };
    settle(6);
    auto lines = [&] { return latest.value("ocr").toObject().value("lines").toArray(); };
    verify(lines().size() == 1 && !lines()[0].toObject().value("text").toString().isEmpty(),
           "real local OCR transcribes the example at startup");
    qInfo().noquote() << "seed recognition:" << lines()[0].toObject().value("text").toString();

    const auto area = paper->inkArea();
    const QPoint press(area.left() + .3 * area.width(), area.top() + .72 * area.height());
    QTest::mousePress(paper, Qt::LeftButton, {}, press);
    bool recognizedMidStroke = false;
    QElapsedTimer midStrokeTimer;
    midStrokeTimer.start();
    int step = 0;
    while (midStrokeTimer.elapsed() < 15000 && !recognizedMidStroke) {
        ++step;
        const int phase = step % 120;
        const int offset = phase <= 60 ? phase : 120 - phase;
        QTest::mouseMove(paper, press + QPoint(offset, 0));
        read();
        if (latest.value("activeStrokeId").toInt() > 0 && lines().size() == 2)
            recognizedMidStroke = true;
    }
    verify(latest.value("strokes").toArray().size() == 7 && latest.value("activeStrokeId").toInt() == 7,
           "subscription exposes the unfinished stroke");
    verify(recognizedMidStroke, "OCR updates while the pointer is still moving");
    const int finalPhase = step % 120;
    const int finalOffset = finalPhase <= 60 ? finalPhase : 120 - finalPhase;
    QTest::mouseRelease(paper, Qt::LeftButton, {}, press + QPoint(finalOffset, 0));
    settle(7);
    verify(lines().size() == 2, "multiple transcribed lines remain in context");

    triggerAction("撤销");
    settle(6);
    verify(lines().size() == 1, "undo invalidates the removed transcription");
    triggerAction("重做");
    settle(7);
    verify(lines().size() == 2, "redo restores the transcription");
    triggerAction("撤销");
    settle(6);

    chooseTool("钢笔");
    auto *brushes=dynamic_cast<BrushPanel*>(desk.findChild<QWidget*>("brushPanel"));
    auto *brushWidth=desk.findChild<QDoubleSpinBox*>("brushWidth");
    auto *brushPressure=desk.findChild<QCheckBox*>("brushPressure");
    auto *brushColor=desk.findChild<QPushButton*>("brushColor");
    auto *presetName=desk.findChild<QLineEdit*>("brushPresetName");
    auto *savePreset=desk.findChild<QPushButton*>("saveBrushPreset");
    auto *presets=desk.findChild<QComboBox*>("brushPresets");
    verify(brushes && brushWidth && brushPressure && brushColor && presetName && savePreset && presets,
           "visible brush controls expose color, width, pressure, and reusable presets");
    QTimer::singleShot(50,[&]{
        if(auto *dialog=qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
            dialog->setCurrentColor(QColor("#d02070")); dialog->accept();
        }
    });
    brushColor->click(); app.processEvents();
    brushWidth->setValue(5.5); brushPressure->setChecked(false);
    presetName->setText("Regression pen"); savePreset->click(); app.processEvents();
    presets->setCurrentText("Regression pen"); app.processEvents();
    verify(brushes->appearance(Tool::Pen).color==QColor("#d02070") &&
           qFuzzyCompare(brushes->appearance(Tool::Pen).width,5.5) &&
           !brushes->appearance(Tool::Pen).pressureSensitive,
           "saved brush preset reapplies pen color, width, and pressure mode");
    BrushPanel restartedBrushPanel2;
    verify(restartedBrushPanel2.findChild<QComboBox*>("brushPresets")->findText("Regression pen")>=0,
           "brush presets remain available to a newly opened application session");
    brushes->setTool(Tool::Marker);
    verify(brushes->appearance(Tool::Marker).color==QColor("#f6c03e") &&
           brushes->appearance(Tool::Marker).width==12,
           "pen and highlighter keep independent appearances");
    brushes->setTool(Tool::Pen);
    gesture({{.1, .5}, {.22, .55}, {.25, .5}});
    verify(paper->strokes.size() == 7 && paper->strokes.last().brush.color==QColor("#d02070") &&
           qFuzzyCompare(paper->strokes.last().brush.width,5.5) && !paper->strokes.last().brush.pressureSensitive,
           "new pen stroke snapshots its selected immutable appearance");
    QImage brushRendered(paper->size(),QImage::Format_ARGB32_Premultiplied); brushRendered.fill(Qt::transparent);
    paper->render(&brushRendered);
    const auto renderedPoint=paper->inkArea();
    verify(brushRendered.pixelColor(qRound(renderedPoint.left()+.16*renderedPoint.width()),
                                    qRound(renderedPoint.top()+.525*renderedPoint.height()))==QColor("#d02070"),
           "canvas rendering uses the saved per-stroke color");
    chooseTool("荧光笔");
    QTimer::singleShot(50,[&]{
        if(auto *dialog=qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
            dialog->setCurrentColor(QColor("#50b8e8")); dialog->accept();
        }
    });
    brushColor->click(); app.processEvents();
    brushWidth->setValue(16); brushPressure->setChecked(true);
    gesture({{.4, .4}, {.6, .4}});
    verify(paper->strokes.size() == 8 && paper->strokes.last().tool == Tool::Marker &&
           paper->strokes.last().brush.color==QColor("#50b8e8") && paper->strokes.last().brush.width==16 &&
           paper->strokes.last().brush.pressureSensitive,
           "marker input snapshots its own color, width, and pressure mode");
    chooseTool("整笔擦");
    gesture({{.5, .38}, {.5, .42}});
    verify(paper->strokes.size() == 7, "stroke eraser removes ink");
    triggerAction("撤销");
    verify(paper->strokes.size() == 8, "undo restores erased ink");
    triggerAction("重做");
    verify(paper->strokes.size() == 7, "redo reapplies erasure");
    settle(7);

    const auto revisionBeforeLasso = latest.value("revision");
    chooseTool("圈选");
    gesture({{.06, .15}, {.35, .15}, {.35, .32}, {.06, .32}, {.06, .15}});
    verify(paper->selection.size() == 6 && paper->readStrokes(paper->selection).size() == 6,
           "lasso selects the existing example strokes");
    QPushButton *ask = button("问墨伴");
    verify(ask->isVisible() && !paper->strokeImage(paper->selection).isNull(),
           "lasso displays a margin note with its selected ink");
    auto *discussion = desk.findChild<QWidget *>("thread");
    verify(discussion && !discussion->isVisible(), "discussion waits for an explicit request");
    QTest::mouseClick(ask, Qt::LeftButton);
    app.processEvents();
    verify(discussion->isVisible(), "asking opens the anchored discussion");
    auto *offlineQuestion = discussion->findChild<QLineEdit*>();
    QTest::keyClicks(offlineQuestion, "offline draft");
    QTest::keyClick(offlineQuestion, Qt::Key_Return);
    verify(offlineQuestion->text() == "offline draft" && desk.findChild<QPushButton*>("retryTutor")->isVisible(),
           "no backend keeps the draft for explicit retry before further writing and OCR");
    read();
    verify(latest.value("revision") == revisionBeforeLasso,
           "lasso and discussion do not change the OCR revision");

    chooseTool("整笔擦");
    gesture({{.02, .52}, {.4, .52}});
    settle(6);
    verify(lines().size() == 1, "erased line disappears from local agent context");

    triggerAction("添加下一页");
    auto *pageScroll=desk.findChild<QScrollArea*>("pagesScrollArea");
    verify(pageScroll && pageScroll->verticalScrollBar()->maximum()>0 && pageScroll->verticalScrollBar()->value()>0,
        "adding a page recomputes scroll range and brings the new page into view");
    Paper *secondPage=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget))
        if(candidate!=paper) secondPage=candidate;
    verify(secondPage && secondPage->strokes.isEmpty(), "UI adds a separate blank notebook page");
    secondPage->pageMillimeters={210,297};
    desk.findChild<QAction*>("fitPage")->trigger(); app.processEvents();
    auto drawOn=[&](Paper *canvas, std::initializer_list<QPointF> points) {
        QPoint end; bool first=true;
        for(const auto point:points) {
            const auto area=canvas->inkArea(); end={qRound(area.x()+point.x()*area.width()),qRound(area.y()+point.y()*area.height())};
            if(first) QTest::mousePress(canvas,Qt::LeftButton,{},end); else QTest::mouseMove(canvas,end);
            first=false;
        }
        QTest::mouseRelease(canvas,Qt::LeftButton,{},end); app.processEvents();
    };
    chooseTool("钢笔");
    drawOn(secondPage,{{.13,.22},{.145,.25},{.16,.22}});
    drawOn(secondPage,{{.16,.22},{.14,.28},{.13,.285}});
    drawOn(secondPage,{{.19,.233},{.225,.233}});
    drawOn(secondPage,{{.19,.249},{.225,.249}});
    drawOn(secondPage,{{.253,.222},{.283,.258}});
    drawOn(secondPage,{{.282,.222},{.251,.26}});
    verify(secondPage->strokes.size()==6 && paper->strokes.size()==6,
           "UI writing and page-local undo history leave page one unchanged");
    QAction *paperSettingsAction=nullptr;
    for(auto *action:desk.findChildren<QAction*>()) if(action->objectName()=="paperSettings") paperSettingsAction=action;
    verify(paperSettingsAction!=nullptr,"normal notebook menu exposes paper settings");
    secondPage->setFocus();app.processEvents();
    verify(desk.findChild<QLabel*>("status")->text().contains("第 2 页"),
           "second page becomes the active page through the normal page interaction");
    bool paperDialogApplied=false;
    QTimer paperDialogPoll;paperDialogPoll.setInterval(10);
    QObject::connect(&paperDialogPoll,&QTimer::timeout,[&]{
        auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if(!dialog || dialog->objectName()!="paperSettingsDialog")return;
        auto *pageStyle=dialog->findChild<QComboBox*>("paperStyle");
        auto *pageSpacing=dialog->findChild<QDoubleSpinBox*>("gridSideMm");
        if(!pageStyle || !pageSpacing)return;
        pageStyle->setCurrentIndex(pageStyle->findData("grid"));pageSpacing->setValue(6.5);
        dialog->findChild<QPushButton*>("paperSettingsApply")->click();paperDialogApplied=true;
    });
    paperDialogPoll.start();paperSettingsAction->trigger();paperDialogPoll.stop();
    verify(paperDialogApplied && secondPage->paperStyle=="grid" && secondPage->gridSpacing==6.5 &&
           paper->paperStyle=="blank","normal menu applies paper settings only to selected second page");
    bool pageTwoRecognized=false; QElapsedTimer pageTwoTimer; pageTwoTimer.start();
    while(pageTwoTimer.elapsed()<30000 && !pageTwoRecognized) {
        read(); auto ocr=latest.value("ocr").toObject(); auto ocrLines=ocr.value("lines").toArray();
        pageTwoRecognized=latest.value("strokes").toArray().size()==6 && ocr.value("status")=="current" &&
            !ocrLines.isEmpty() && !ocrLines.first().toObject().value("text").toString().trimmed().isEmpty();
    }
    verify(pageTwoRecognized,"active page two updates real OCR through the existing PID subscription");
    triggerAction("撤销"); verify(secondPage->strokes.size()==5 && paper->strokes.size()==6,
        "undo targets only the active page");
    triggerAction("重做"); verify(secondPage->strokes.size()==6,
        "redo restores ink on the active page");
    chooseTool("圈选");
    drawOn(secondPage,{{.06,.15},{.35,.15},{.35,.32},{.06,.32},{.06,.15}});
    verify(secondPage->selection.size()==6,"lasso selection remains scoped to page two");
    auto *scroll=desk.findChild<QScrollArea*>("pagesScrollArea");
    auto *pageNote=desk.findChild<QFrame*>("note");
    verify(scroll && pageNote && pageNote->isVisible() && scroll->viewport()->rect().contains(QRect(scroll->viewport()->mapFromGlobal(pageNote->mapToGlobal(QPoint(0,0))),pageNote->size())),
        "active page margin note intersects the visible scroll viewport");
    QTemporaryDir tmp;
    const QString notebookPath=tmp.filePath("lesson.inkmate");
    auto answerDialog=[&](const QString &action,const QString &path,bool discard) {
        bool answered=false, selected=false;
        QElapsedTimer dialogDeadline; dialogDeadline.start();
        QTimer poll; poll.setInterval(20);
        QObject::connect(&poll,&QTimer::timeout,[&]{
            QWidget *modal=QApplication::activeModalWidget();
            if(dialogDeadline.elapsed()>5000) { if(modal && modal->isVisible()) modal->close(); poll.stop(); return; }
            if(!modal || !modal->isVisible()) return;
            if(discard && !answered) if(auto *box=qobject_cast<QMessageBox*>(modal)) {
                answered=true; box->button(QMessageBox::Discard)->click(); return;
            }
            if(auto *file=qobject_cast<QFileDialog*>(modal)) {
                file->setDirectory(QFileInfo(path).absolutePath());
                for(auto *edit:file->findChildren<QLineEdit*>()) edit->setText(path);
                file->selectFile(path);
                const auto chosen=file->selectedFiles();
                qInfo() << "file dialog selection" << chosen << "expected" << path;
                const bool matches=!chosen.isEmpty() && QDir::cleanPath(QFileInfo(chosen.first()).absoluteFilePath())==QDir::cleanPath(QFileInfo(path).absoluteFilePath());
                if(matches) { selected=true; static_cast<QDialog*>(file)->accept(); }
            }
        });
        poll.start(); triggerAction(action); poll.stop();
        return selected;
    };
    verify(answerDialog("保存笔记…",notebookPath,false) && QFileInfo::exists(notebookPath),
        "notebook is saved as one portable file through the UI");
    QFile offlineFile(notebookPath);
    verify(offlineFile.open(QIODevice::ReadOnly), "saved offline notebook is readable");
    auto offlineBook = Notebook::fromJson(QJsonDocument::fromJson(offlineFile.readAll()).object());
    offlineFile.close();
    verify(offlineBook && !offlineBook->annotations.isEmpty() && offlineBook->annotations.first().retryPending &&
           offlineBook->annotations.first().draft == "offline draft", "offline draft survives handwriting, OCR and save");
    chooseTool("钢笔"); drawOn(secondPage,{{.7,.7},{.74,.72}});
    verify(secondPage->strokes.size()==7,"a post-save pen gesture marks the document unsaved");
        verify(answerDialog("打开笔记…",notebookPath,true),"destructive open prompts before replacing unsaved work");
    Paper *reopenedPageTwo=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget))
        if(candidate->property("pageId").toString()!=paper->property("pageId").toString()) reopenedPageTwo=candidate;
    verify(reopenedPageTwo && reopenedPageTwo->strokes.size()==6,
        "UI reopen restores both saved pages and discards only after confirmation");
    verify(reopenedPageTwo->paperStyle=="grid" && reopenedPageTwo->gridSpacing==6.5 &&
           paper->paperStyle=="blank",
           "UI save and reopen restores second page configuration without changing first page");
    chooseTool("钢笔"); drawOn(reopenedPageTwo,{{.7,.7},{.74,.72}});
    verify(reopenedPageTwo->strokes.size()==7,"writing remains available after UI reopen");
    triggerAction("撤销"); verify(reopenedPageTwo->strokes.size()==6,
        "undo remains bound to the reopened active page");
    qInfo() << "final revision" << latest.value("revision")
            << "recognized" << latest.value("ocr").toObject().value("revision");

    const QString pdfFixture=qEnvironmentVariable("INKMATE_PDF_FIXTURE");
    if(!pdfFixture.isEmpty()) {
        const QString disposableOriginal=tmp.filePath("fresh-original.pdf");
        const QString portableNotebook=tmp.filePath("lecture.inkmate");
        verify(QFile::copy(pdfFixture,disposableOriginal),"acceptance fixture copied to a fresh temporary original");
        verify(answerDialog("导入 PDF 讲义…",disposableOriginal,true),"UI imports the mixed-size lecture PDF");
        QList<Paper*> lecturePages;
        for(auto *widget:desk.findChildren<QWidget*>()) if(auto *canvas=dynamic_cast<Paper*>(widget))
            if(canvas->property("sourcePdfPage").toInt()>=0) lecturePages.append(canvas);
        verify(lecturePages.size()==4,"import creates one editable notebook page per PDF page");
        for(int i=0;i<4;++i) {
            Paper *page=nullptr;
            for(auto *candidate:lecturePages) if(candidate->property("sourcePdfPage").toInt()==i) page=candidate;
            verify(page && !page->sourcePagePng.isEmpty(),"each PDF page has a real, compressed background render");
        }
        Paper *rotated=nullptr; Paper *cropped=nullptr;
        for(auto *page:lecturePages) {
            if(page->property("sourcePdfPage").toInt()==2) rotated=page;
            if(page->property("sourcePdfPage").toInt()==3) cropped=page;
        }
        verify(rotated && qAbs(rotated->pageMillimeters.width()-279.4)<.02 &&
               qAbs(rotated->pageMillimeters.height()-215.9)<.02,
               "90-degree PDF rotation determines the displayed page orientation and size");
        verify(cropped && qAbs(cropped->pageMillimeters.width()-139.7)<.02 &&
               qAbs(cropped->pageMillimeters.height()-197.202)<.03,
               "PDF crop box determines the displayed page size");
        verify(answerDialog("保存笔记…",portableNotebook,false) && QFileInfo(portableNotebook).size()>QFileInfo(disposableOriginal).size(),
               "saved notebook is a single file containing the complete PDF");
        verify(QFile::remove(disposableOriginal),"temporary original PDF is removed before reopening");
        verify(answerDialog("打开笔记…",portableNotebook,false),"saved PDF notebook reopens after its original is removed");
        rotated=nullptr;
        for(auto *widget:desk.findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget))
            if(candidate->property("sourcePdfPage").toInt()==2) rotated=candidate;
        verify(rotated && !rotated->sourcePagePng.isEmpty() && rotated->strokes.isEmpty(),
               "reopened notebook renders its embedded lecture without the original file");
        chooseTool("钢笔");
        drawOn(rotated,{{.31,.68},{.36,.71}});
        const auto firstSample=rotated->strokes.first().samples.first().page;
        verify(rotated->strokes.size()==1 && qAbs(firstSample.x()-.31)<.01 && qAbs(firstSample.y()-.68)<.01,
               "reopened PDF page accepts normalized, individually editable ink");
        triggerAction("保存笔记…");
        verify(answerDialog("打开笔记…",portableNotebook,false),"edited portable notebook can be reopened again");
        rotated=nullptr;
        for(auto *widget:desk.findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget))
            if(candidate->property("sourcePdfPage").toInt()==2) rotated=candidate;
        verify(rotated && rotated->strokes.size()==1 && !rotated->sourcePagePng.isEmpty(),
               "save and reopen preserve the source mapping, PDF background, and editable stroke");
    }
    return 0;
}
