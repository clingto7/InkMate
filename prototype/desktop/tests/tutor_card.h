// Included by regression.cpp to exercise the same Qt window and public actions.
static QJsonObject remoteAction(const QString &digits, QJsonObject action) {
    QNetworkAccessManager network;
    QNetworkRequest request(QUrl(TutorScheduler::backend()+"/api/v1/sessions/"+digits+"/actions"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply=network.post(request,QJsonDocument(action).toJson());
    verify(QTest::qWaitFor([&]{return reply->isFinished();},10000) && !reply->error(), "mobile action accepted");
    return QJsonDocument::fromJson(reply->readAll()).object();
}

static int verifyCard(QApplication &app, bool integration) {
    QTemporaryDir tmp;
    verify(tmp.isValid(),"isolated tutor test directory");
    QSettings().setValue("files/defaultDirectory",tmp.path());
    auto book=Notebook::create();
    int count=2;
    if (integration) {
        const auto address=qEnvironmentVariable("INKMATE_TEST_BACKEND");
        verify(TutorScheduler::validBackend(address) && QHostAddress(QUrl(address).host()).isLoopback(),
               "integration test only uses explicit loopback service");
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        qputenv("INKMATE_BACKEND_URL",address.toUtf8());
        QFile lecture(qEnvironmentVariable("INKMATE_EST3306_PDF"));
        verify(lecture.open(QIODevice::ReadOnly),"open EST3306");
        book.embeddedPdf=lecture.readAll();
        count=61;
    } else {
        QBuffer buffer(&book.embeddedPdf);
        buffer.open(QIODevice::WriteOnly);
        QPdfWriter writer(&buffer);
        QPainter paint(&writer);
        paint.drawText(100,300,"MAP probability");
        writer.newPage();
        paint.drawText(100,300,"Sign and threshold");
        paint.end();
    }
    // A blank writing page precedes the source pages. Raw notebook indexes would jump one page short.
    for (int i=0;i<count;++i) {
        NotebookPage page;
        page.id=QUuid::createUuid().toString(QUuid::WithoutBraces);
        page.sourcePdfPage=i;
        book.pages.append(page);
    }
    QFile file(tmp.filePath("session.inkmate"));
    verify(file.open(QIODevice::WriteOnly),"create test notebook");
    file.write(QJsonDocument(book.toJson()).toJson());
    file.close();
    int queries=0, uploads=0, notes=0;
    QJsonObject paired;
    TutorScheduler::Completion delayed;
    bool deferSync=false;
    TutorScheduler::Transport transport;
    if (!integration) transport=[&](QString route,QJsonObject body,TutorScheduler::Completion done){
        if (route.startsWith("/api/v1/lectures/")) {
            bool upload=route.endsWith("/index");
            if (upload) {
                ++uploads;
                verify(body["pages"].toArray().size()==2,"index has both text pages");
            } else ++queries;
            done({{"pdfSha256",route.section('/',4,4)},{"indexed",upload},{"pageCount",2}});
        } else if (route.endsWith("/pair")) {
            paired=body;
            verify(!body["activeAnchor"].toObject().contains("draft") && !body["cropImageBase64"].toString().isEmpty(),
                   "handoff includes the crop but excludes local draft");
            done({{"pairCode","012345"},{"sessionId","session"},{"revision",1}});
        } else if (route.endsWith("/012345")) {
            if (deferSync) { delayed=done; return; }
            auto remote=paired["activeAnchor"].toObject();
            remote["status"]="understood";
            done({{"sessionId","session"},{"pairCode","012345"},{"revision",2},
                  {"notebookId",book.id},{"activeAnchor",remote}});
        } else {
            verify(uploads==1 && !body["contextImageBase64"].toString().isEmpty() &&
                   !body["cropImageBase64"].toString().isEmpty(),"tutor request follows successful index with both images");
            if (route.endsWith("margin-note")) ++notes;
            body["tentativeText"]="a+b";
            body["hint"]="Check the sign";
            body["lectureRefs"]=QJsonArray{QJsonObject{{"pageIndex",1},{"label","Page 2"},{"snippet","Sign"}}};
            body["reply"]="Consider the threshold";
            done(body);
        }
    };
    Desk desk(transport);
    desk.show(); app.processEvents();
    if (!integration) {
        QTimer::singleShot(0,&desk,[]{
            if (auto *dialog=qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
                dialog->setTextValue("http://127.0.0.1:8787/");
                dialog->accept();
            }
        });
        desk.findChild<QAction*>("configureBackend")->trigger();
        verify(TutorScheduler::backend()=="http://127.0.0.1:8787","settings accept and normalize loopback address");
        qputenv("INKMATE_BACKEND_URL","https://example.invalid");
        verify(TutorScheduler::backend()=="https://example.invalid" &&
               !TutorScheduler::validBackend("http://example.invalid"),"environment takes precedence, remote HTTP rejected");
        qunsetenv("INKMATE_BACKEND_URL");
    }
    auto open=[&]{
        QTimer poll;
        QElapsedTimer timer;
        timer.start();
        QObject::connect(&poll,&QTimer::timeout,[&]{
            auto *modal=QApplication::activeModalWidget();
            if (auto *box=qobject_cast<QMessageBox*>(modal)) qFatal("Unexpected dialog: %s",qPrintable(box->text()));
            if (timer.elapsed()>10000) qFatal("Open dialog timeout");
            if (auto *dialog=qobject_cast<QFileDialog*>(modal)) {
                dialog->setDirectory(tmp.path());
                for (auto *edit : dialog->findChildren<QLineEdit*>()) edit->setText(file.fileName());
                dialog->selectFile(file.fileName());
                if (dialog->selectedFiles().value(0)!=file.fileName()) return;
                static_cast<QDialog*>(dialog)->accept();
                if (!dialog->isVisible()) poll.stop();
            }
        });
        poll.start(20);
        desk.findChild<QAction*>("shortcut_openNotebook")->trigger();
        app.processEvents();
    };
    open();
    auto *canvas=firstCanvas(desk);
    auto *hint=desk.findChild<QLabel*>("tutorHint");
    auto *marker=desk.findChild<QPushButton*>("anchorMarker");
    auto *thread=desk.findChild<QWidget*>("thread");
    auto *code=desk.findChild<QLabel*>("pairCode");
    auto *pair=desk.findChild<QPushButton*>("pairAnchor");
    auto *sync=desk.findChild<QPushButton*>("syncAnchor");
    testGesture(canvas,Tool::Pen);
    testGesture(canvas,Tool::Lasso,{-10,-10});
    verify(QTest::qWaitFor([&]{return pair->isEnabled() && hint->isVisible() && !hint->text().isEmpty() &&
              desk.findChild<QPushButton*>("lectureRef")->isVisible();},30000),
           "PDF assistance yields a hint and a source link");
    verify(!thread->isVisible() && marker->text().startsWith("?"), "question marker opens without discussion");
    correctSign(desk);
    verify(QTest::qWaitFor([&]{return pair->isEnabled();},10000) &&
           desk.findChild<QLabel*>("transcript")->text().contains("a-b"), "corrected transcript displayed");
    desk.findChild<QPushButton*>("ask")->click();
    auto *input=thread->findChild<QLineEdit*>();
    QTest::keyClicks(input,"why");
    QTest::keyClick(input,Qt::Key_Return);
    verify(QTest::qWaitFor([&]{return input->text().isEmpty();},10000),"discussion round-trip succeeds");
    QTest::keyClicks(input,"private draft");
    pair->click();
    verify(QTest::qWaitFor([&]{return code->isVisible();},10000),"pair code visible");
    const auto digits=code->text().right(6);
    verify(QRegularExpression("^[0-9]{6}$").match(digits).hasMatch(),"six-digit code");
    if (integration) {
        const auto result=remoteAction(digits,{{"actionType","correct_transcription"},{"correctedText","a-c"},{"baseRevision",1}});
        verify(result["revision"]==2,"corrected snapshot advances revision");
        remoteAction(digits,{{"actionType","ask_followup"},{"question","MAP?"},{"baseRevision",2}});
        remoteAction(digits,{{"actionType","mark_understood"},{"baseRevision",3}});
    } else verify(queries==1 && uploads==1 && notes==2 && digits=="012345","one shared index, two versions, leading zero retained");
    sync->click();
    verify(QTest::qWaitFor([&]{return marker->text()=="✓";},10000) && !hint->isVisible() &&
           !thread->isVisible() && marker->parentWidget()->width()<=40,"synced understood status collapses to a check mark");
    desk.findChild<QAction*>("shortcut_saveNotebook")->trigger();
    verify(file.open(QIODevice::ReadOnly),"read saved v3");
    auto saved=Notebook::fromJson(QJsonDocument::fromJson(file.readAll()).object());
    file.close();
    verify(saved && saved->annotations.size()==1,"saved one anchored note");
    const auto &a=saved->annotations.first();
    verify(a.status=="understood" && a.draft=="private draft" && a.requestVersion==(integration?5:3) &&
           a.correctedText.value_or("")==(integration?"a-c":"a-b") && a.messages.size()==(integration?4:2),
           "remote history, correction and check persisted, unsent desktop draft preserved");
    if (!integration) {
        marker->click();
        deferSync=true;
        sync->click();
        verify(bool(delayed),"hold a refresh in flight");
        correctSign(desk);
        auto remote=paired["activeAnchor"].toObject();
        remote["requestVersion"]=8;
        remote["correctedText"]="obsolete";
        delayed({{"sessionId","session"},{"pairCode","012345"},{"revision",4},
                 {"notebookId",book.id},{"activeAnchor",remote}});
        verify(desk.findChild<QLabel*>("transcript")->text().contains("a-b") &&
               !code->isVisible(),"late phone update cannot overwrite a local correction");
        desk.findChild<QPushButton*>("markUnderstood")->click();
        desk.findChild<QAction*>("shortcut_saveNotebook")->trigger();
        open();
    }
    verify(marker->text()=="✓" && !hint->isVisible(),"understood marker remains collapsed");
    marker->click();
    verify(hint->isVisible() && !thread->isVisible(),"check mark reopens the card only");
    auto *link=desk.findChild<QPushButton*>("lectureRef");
    const int page=link->property("pdfPage").toInt()+2;
    link->click();
    verify(desk.findChild<QLabel*>("status")->text().contains(QString("第 %1 页").arg(page)),
           "source link resolves PDF identity across inserted pages");
    return 0;
}
