#include "livecontext.h"
#include "privatepython.h"
#include <algorithm>
#include <cstdio>

static QString endpoint(qint64 pid) { return QString("inkmate-context-%1").arg(pid); }

LiveContext::LiveContext(Paper *canvas) : QObject(canvas), paper(canvas) {
    for (QTimer *t : {&pause, &deadline, &publish, &timeout}) t->setSingleShot(true);
    connect(&pause, &QTimer::timeout, this, &LiveContext::recognize);
    connect(&deadline, &QTimer::timeout, this, &LiveContext::recognize);
    connect(&publish, &QTimer::timeout, this, &LiveContext::broadcast);
    connect(&timeout, &QTimer::timeout, this, [this]{ worker.kill(); fail("识别超时"); });
    connect(&worker, &QProcess::readyReadStandardOutput, this, &LiveContext::receive);
    connect(&worker, &QProcess::readyReadStandardError, this, [this]{
        const auto message = worker.readAllStandardError().trimmed();
        if (!message.isEmpty()) qDebug().noquote() << message;
    });
    connect(&worker, &QProcess::finished, this, [this]{ if (busy) fail("OCR 进程已退出"); });
    connect(&worker, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e){
        if (e == QProcess::FailedToStart) fail("无法启动 OCR，请检查 Python 环境");
    });

    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(endpoint(QCoreApplication::applicationPid())))
        qWarning() << "Agent context unavailable:" << server.errorString();
    connect(&server, &QLocalServer::newConnection, this, [this]{
        while (auto *client = server.nextPendingConnection()) {
            client->setParent(this);
            connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            client->write(QJsonDocument(snapshot()).toJson(QJsonDocument::Compact) + '\n');
            client->setProperty("delivered", updateNumber);
        }
    });
    inkChanged();
}

LiveContext::~LiveContext() {
    worker.disconnect(this);
    if (worker.state() != QProcess::NotRunning) {
        worker.kill();
        worker.waitForFinished(1000);
    }
}

void LiveContext::setPaper(Paper *canvas) {
    pause.stop(); deadline.stop(); timeout.stop();
    busy = false; previous.clear(); batch.clear(); requested.clear();
    if (worker.state() != QProcess::NotRunning) {
        worker.kill(); worker.waitForFinished(1000);
    }
    worker.readAllStandardOutput(); worker.readAllStandardError();
    paper = canvas; revision = 0; recognizedRevision = 0; failure.clear(); retryDelay.invalidate();
    inkChanged();
}

void LiveContext::inkChanged() {
    ++revision;
    pause.start(160);
    if (!deadline.isActive()) deadline.start(500);
    notify();
}

void LiveContext::notify() {
    ++updateNumber;
    if (!publish.isActive()) publish.start(80);
    if (statusChanged) statusChanged();
}

void LiveContext::broadcast() {
    QByteArray data;
    for (auto *client : findChildren<QLocalSocket*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (client->state() != QLocalSocket::ConnectedState) continue;
        if (client->property("delivered").toULongLong() == updateNumber) continue;
        // A slow reader receives the latest snapshot once its previous write drains.
        if (client->bytesToWrite()) { publish.start(80); continue; }
        if (data.isEmpty()) data = QJsonDocument(snapshot()).toJson(QJsonDocument::Compact) + '\n';
        client->write(data);
        client->setProperty("delivered", updateNumber);
    }
}

QList<LiveContext::Line> LiveContext::groupLines() const {
    // Paper coordinates are normalized, so resizing the window cannot move ink to a new line.
    QList<Line> pieces;
    for (const auto &s : paper->strokes) {
        if (s.tool != Tool::Pen || s.samples.isEmpty()) continue;
        QRectF bounds(s.samples.first().page, QSizeF(.00001,.00001));
        for (const auto &p : s.samples) bounds |= QRectF(p.page, QSizeF(.00001,.00001));
        pieces.append({{s.id}, {s.samples.size()}, bounds, {}, {}});
    }
    std::stable_sort(pieces.begin(), pieces.end(), [](const Line &a,const Line &b){
        return a.bounds.top() < b.bounds.top();
    });
    QList<Line> lines;
    for (const auto &piece : pieces) {
        if (lines.isEmpty() || piece.bounds.top() > lines.last().bounds.bottom()+.015) {
            lines.append(piece);
        } else {
            auto &line = lines.last();
            line.ids += piece.ids;
            line.sizes += piece.sizes;
            line.bounds |= piece.bounds;
        }
    }
    return lines;
}

void LiveContext::recognize() {
    pause.stop(); deadline.stop();
    if (busy || recognizedRevision == revision) return;
    if (retryDelay.isValid() && retryDelay.elapsed()<3000) {
        deadline.start(int(3000-retryDelay.elapsed())); return;
    }
    busy = true;
    batchRevision = revision;
    batch = groupLines();
    requested.clear();
    QJsonArray images;
    for (qsizetype i=0; i<batch.size(); ++i) {
        auto &line = batch[i];
        auto cached = std::find_if(previous.cbegin(),previous.cend(),[&](const Line &old){
            return line.ids == old.ids && line.sizes == old.sizes;
        });
        if (cached != previous.cend()) {
            line.text = cached->text; line.score = cached->score;
            continue;
        }
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        if (!paper->strokeImage(line.ids).save(&buffer,"PNG")) { fail("无法读取笔迹图像"); return; }
        images.append(QString::fromLatin1(png.toBase64()));
        requested.append(i);
    }
    if (requested.isEmpty()) { commitBatch(); return; }
    if (worker.state() == QProcess::NotRunning) {
        QFile script(":/inkmate/ocr.py");
        if (!script.open(QIODevice::ReadOnly)) { fail("找不到 OCR 脚本"); return; }
        const auto python=configurePrivatePython(worker);
        worker.start(python, {"-u","-c",QString::fromUtf8(script.readAll()),"--stream"});
    }
    worker.write(QJsonDocument(images).toJson(QJsonDocument::Compact)+'\n');
    timeout.start(30000);
}

void LiveContext::receive() {
    while (worker.canReadLine()) {
        const auto reply = QJsonDocument::fromJson(worker.readLine());
        if (!busy) continue;
        if (!reply.isArray() || reply.array().size() != requested.size()) {
            fail("无法读取 OCR 结果"); continue;
        }
        const auto rows = reply.array();
        for (qsizetype n=0; n<requested.size(); ++n) {
            const auto row = rows.at(n).toObject();
            auto &line = batch[requested[n]];
            line.text = row.value("text").toString();
            line.score = row.value("score");
        }
        commitBatch();
    }
}

void LiveContext::commitBatch() {
    previous = batch;
    recognizedRevision = batchRevision;
    busy = false; timeout.stop(); failure.clear();
    notify();
    if (revision != recognizedRevision && !pause.isActive() && !deadline.isActive()) pause.start(0);
}

void LiveContext::fail(const QString &message) {
    busy = false; timeout.stop(); failure = message; retryDelay.restart(); notify();
}

QJsonObject LiveContext::snapshot() const {
    QList<int> ids;
    QSet<int> visible;
    for (const auto &s : paper->strokes) { ids.append(s.id); visible.insert(s.id); }
    QJsonArray lines;
    for (const auto &line : previous) {
        if (!std::all_of(line.ids.cbegin(),line.ids.cend(),[&](int id){return visible.contains(id);})) continue;
        QJsonArray anchor;
        for (int id : line.ids) anchor.append(id);
        const auto r=line.bounds;
        lines.append(QJsonObject{{"strokeIds",anchor},{"text",line.text},{"score",line.score},
                                 {"bounds",QJsonArray{r.x(),r.y(),r.width(),r.height()}}});
    }
    QJsonObject ocr{{"revision",qint64(recognizedRevision)},{"lines",lines},
                    {"status",failure.isEmpty() ? (revision==recognizedRevision ? "current" : "pending") : "error"}};
    if (!failure.isEmpty()) ocr.insert("error",failure);
    return {{"revision",qint64(revision)},{"activeStrokeId",paper->activeStrokeId()},
            {"pageId",paper->property("pageId").toString()},
            {"strokes",paper->readStrokes(ids)},{"ocr",ocr}};
}

int readAgentContext(const QString &arg, bool watch) {
    bool ok;
    const auto pid = arg.toLongLong(&ok);
    if (!ok || pid <= 0) { fprintf(stderr,"Expected a running InkMate process ID\n"); return 2; }
    QLocalSocket client;
    client.connectToServer(endpoint(pid),QIODevice::ReadOnly);
    if (!client.waitForConnected(1500)) { fprintf(stderr,"No InkMate session for that PID\n"); return 1; }
    do {
        while (!client.canReadLine()) {
            if (!client.waitForReadyRead(-1)) return watch ? 0 : 1;
        }
        const auto frame=client.readLine();
        if (fwrite(frame.constData(),1,size_t(frame.size()),stdout)!=size_t(frame.size())) return 1;
        fflush(stdout);
    } while (watch);
    return 0;
}
