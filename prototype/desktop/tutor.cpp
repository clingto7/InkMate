#include "tutor.h"
#include "pdfdocument.h"
#include <QNetworkReply>
#include <QHostAddress>
#include <limits>

static bool isPdfRegionAnchor(const Annotation &a) {
    return a.strokeIds.isEmpty() && a.region.isValid() && a.region.width() > 0 && a.region.height() > 0;
}

static QString pngBase64(const QImage &image) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return QString::fromLatin1(bytes.toBase64());
}

static QJsonObject payload(const Notebook &book, const Annotation &a, Paper &canvas,
                           const QJsonObject &snapshot, const QString &question) {
    const auto stored = a.toJson();
    QJsonObject body{{"notebookId", book.id}, {"pageId", a.pageId}, {"anchorId", a.anchorId},
                     {"strokeIds", stored["strokeIds"]}, {"anchorHash", a.anchorHash},
                     {"requestVersion", a.requestVersion}, {"correctedText", stored["correctedText"]},
                     {"messages", stored["messages"]}};
    if (!question.isEmpty()) body["question"] = question;
    if (!book.embeddedPdf.isEmpty())
        body["pdfSha256"] = QString::fromLatin1(QCryptographicHash::hash(book.embeddedPdf, QCryptographicHash::Sha256).toHex());
    const int source = canvas.property("sourcePdfPage").toInt();
    if (source >= 0 && !book.embeddedPdf.isEmpty()) body["sourcePdfPage"] = source;
    QJsonArray lines;
    const auto ocr = snapshot["ocr"].toObject();
    if (snapshot["pageId"].toString() == a.pageId && ocr["status"] == "current") {
        for (auto item : ocr["lines"].toArray()) {
            const auto line = item.toObject();
            lines.append(QJsonObject{{"strokeIds", line["strokeIds"]}, {"text", line["text"]}, {"score", line["score"]}});
        }
    }
    body["ocrLines"] = lines;
    // Render at a fixed resolution, independent of the current zoom.
    QImage page(canvas.pageMillimeters.scaled(1600,1600,Qt::KeepAspectRatio).toSize(), QImage::Format_RGB32);
    QPainter painter(&page);
    canvas.paintForExport(painter, page.rect());
    painter.end();
    body["contextImageBase64"] = pngBase64(page.scaled(900,900,Qt::KeepAspectRatio,Qt::SmoothTransformation));
    QRectF region = a.region;
    if (!region.isValid() && !a.strokeIds.isEmpty())
        for (const auto &stroke : std::as_const(canvas.strokes))
            if (a.strokeIds.contains(stroke.id)) region |= inkBounds(stroke);
    const auto area = region.adjusted(-.015,-.015,.015,.015);
    const auto crop = QRectF(area.x()*page.width(),area.y()*page.height(),
                             area.width()*page.width(),area.height()*page.height()).toAlignedRect();
    body["cropImageBase64"] = crop.isEmpty() ? QString{} : pngBase64(page.copy(crop.intersected(page.rect())));
    return body;
}

TutorScheduler::TutorScheduler(Notebook &book, Transport send)
    : notebook(book), transport(std::move(send)) {}

void TutorScheduler::reset() {
    ++epoch;
    pending.clear();
    sessions.clear();
    exchanges.clear();
    indexed.clear();
    indexing.clear();
}

bool TutorScheduler::retarget(Annotation &a, const QList<Stroke> &ink) {
    QList<int> ids;
    QRectF region;
    if (!a.region.isValid()) return false;
    const auto search = a.region.adjusted(-.015,-.015,.015,.015);
    for (const auto &stroke : ink) {
        const auto bounds = inkBounds(stroke);
        if (!search.intersects(bounds)) continue;
        ids.append(stroke.id);
        region |= bounds;
    }
    if (ids.isEmpty()) return false;
    std::sort(ids.begin(), ids.end());
    a.strokeIds = ids;
    a.region = region;
    a.anchorHash = Annotation::geometryHash(ink, ids);
    a.correctedText.reset();
    a.tentativeText.clear();
    a.hint.clear();
    a.lectureRefs.clear();
    a.stale = false;
    a.status = "open";
    return true;
}

void TutorScheduler::request(Annotation &a, Paper &canvas, const QJsonObject &snapshot,
                             QString question, bool initial) {
    if (a.pageId != canvas.property("pageId").toString() || a.stale) return;
    if (!isPdfRegionAnchor(a) && Annotation::geometryHash(canvas.strokes,a.strokeIds) != a.anchorHash) {
        a.stale = true;
        if (changed) changed(a);
        return;
    }
    if (!initial) {
        if (a.requestVersion == std::numeric_limits<int>::max()) return;
        ++a.requestVersion;
    }
    a.retryQuestion = !question.isEmpty();
    if (a.retryQuestion) a.draft = question;
    a.retryPending = true; // Persist as retryable even if interrupted mid-request.
    const Ticket ticket{epoch, notebook.id, a.pageId, a.anchorId, a.anchorHash, a.requestVersion, question};
    pending.insert(a.anchorId, a.requestVersion);
    if (changed) changed(a);
    auto complete = [self = QPointer<TutorScheduler>(this), ticket](QJsonObject result) {
        if (self) self->finish(ticket, result);
    };
    const auto base = backend();
    if (!transport && !validBackend(base)) return complete({});
    if (ensurePageRendered && canvas.sourcePagePng.isEmpty() && canvas.property("sourcePdfPage").toInt() >= 0)
        ensurePageRendered(canvas);
    const auto body = payload(notebook, a, canvas, snapshot, question);
    const QString route = question.isEmpty() ? "/api/v1/tutor/margin-note" : "/api/v1/tutor/discuss";
    const int currentPdfPage = body.contains("sourcePdfPage") ? body["sourcePdfPage"].toInt(-1) : -1;
    ensureLecture(base, body["pdfSha256"].toString(), currentPdfPage, [this, base, ticket, route, body, complete](bool ok) {
        if (ticket.epoch != epoch || pending.value(ticket.anchor) != ticket.version) return;
        if (!ok) return complete({});
        http(base, route, body, complete);
    });
}

QString TutorScheduler::backend() {
    QString base = qEnvironmentVariable("INKMATE_BACKEND_URL").trimmed();
    if (base.isEmpty()) base = QSettings().value("tutor/backend").toString().trimmed();
    while (base.endsWith('/')) base.chop(1);
    return base;
}

bool TutorScheduler::validBackend(const QString &address) {
    const QUrl url(address, QUrl::StrictMode);
    const bool local = url.host() == "localhost" || QHostAddress(url.host()).isLoopback();
    return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() &&
        !url.hasFragment() && !url.hasQuery() && (url.scheme()=="https" || (local && url.scheme()=="http"));
}

void TutorScheduler::http(QString base, QString route, std::optional<QJsonObject> body, Completion complete) {
    if (transport) return transport(route, body.value_or(QJsonObject{}), complete);
    if (!validBackend(base) || base != backend()) return complete({});
    QNetworkRequest req(QUrl(base + route));
    req.setTransferTimeout(45000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = body ? network.post(req, QJsonDocument(*body).toJson(QJsonDocument::Compact)) : network.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, complete]{
        reply->deleteLater();
        const bool ok = !reply->error() && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200;
        complete(ok ? QJsonDocument::fromJson(reply->readAll()).object() : QJsonObject{});
    });
}

void TutorScheduler::finish(const Ticket &t, const QJsonObject &response) {
    if (t.epoch != epoch || notebook.id != t.book || pending.value(t.anchor) != t.version) return;
    pending.remove(t.anchor);
    for (auto &a : notebook.annotations) {
        if (a.pageId != t.page || a.anchorId != t.anchor || a.requestVersion != t.version || a.anchorHash != t.hash)
            continue;
        if (!isPdfRegionAnchor(a)) {
            for (const auto &page : std::as_const(notebook.pages))
                if (page.id == t.page) a.stale = Annotation::geometryHash(page.strokes, a.strokeIds) != t.hash;
        }
        const bool discuss = !t.question.isEmpty();
        const auto text = response[discuss ? "reply" : "hint"].toString();
        if (response["anchorId"] == t.anchor && response["anchorHash"] == t.hash &&
            response["requestVersion"].toInt() == t.version && !text.trimmed().isEmpty()) {
            auto checked = a.toJson();
            checked["lectureRefs"] = response.value("lectureRefs");
            if (auto parsed = Annotation::fromJson(checked)) {
                a.lectureRefs = parsed->lectureRefs;
                if (discuss) {
                    auto append = [&](const QString &role, const QString &body) {
                        a.messages.append({QUuid::createUuid().toString(QUuid::WithoutBraces), role, body,
                                           QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), "desktop"});
                    };
                    append("learner", t.question);
                    append("tutor", text);
                    if (a.draft == t.question) a.draft.clear();
                } else {
                    a.hint = text;
                    a.tentativeText = response["tentativeText"].toString();
                }
                a.retryPending = false;
                a.retryQuestion = false;
            }
        }
        if (changed) changed(a);
        return;
    }
}

void TutorScheduler::ensureLecture(QString base, QString hash, int currentPdfPage, Ready done) {
    int totalPdfPages = 0;
    for (const auto &page : std::as_const(notebook.pages)) {
        if (page.sourcePdfPage >= 0) totalPdfPages = qMax(totalPdfPages, page.sourcePdfPage + 1);
    }
    const bool chunked = totalPdfPages > 80 && currentPdfPage >= 0;
    const QString key = chunked
        ? QString("%1/%2/w%3").arg(base, hash).arg(currentPdfPage / 20)
        : (base + "/" + hash);
    if (hash.isEmpty() || indexed.contains(key)) return done(true);
    indexing[key].append(std::move(done));
    if (indexing[key].size() > 1) return;
    const auto generation = epoch;
    const auto finishIndex = [this, generation, key](bool ok) {
        if (generation != epoch) return;
        if (ok) indexed.insert(key);
        const auto callbacks = indexing.take(key);
        for (const auto &callback : callbacks) callback(ok);
    };
    auto extractAndUpload = [this, base, hash, currentPdfPage, totalPdfPages, chunked, generation, finishIndex]() {
        const QString route = "/api/v1/lectures/" + hash;
        auto onExtracted = [this, base, hash, route, chunked, generation, finishIndex](QJsonArray pages, QString error) {
            if (generation != epoch) return;
            if (!error.isEmpty() || pages.isEmpty()) return finishIndex(false);
            // No text layer: preserve image-based tutoring without creating an empty index.
            bool hasText = false;
            for (auto page : std::as_const(pages))
                if (!page.toObject()["text"].toString().trimmed().isEmpty()) { hasText = true; break; }
            if (!hasText) return finishIndex(true);
            QJsonObject body{{"title", notebook.title}, {"pages", pages}};
            if (chunked) body["merge"] = true;
            http(base, route + "/index", body,
                 [finishIndex, hash](QJsonObject response) {
                     finishIndex(response["pdfSha256"] == hash && response["indexed"].toBool());
                 });
        };
        if (chunked) {
            const int start = qMax(0, currentPdfPage - 15);
            const int end = qMin(totalPdfPages - 1, currentPdfPage + 15);
            QList<int> subset;
            subset.reserve(end - start + 1);
            for (int i = start; i <= end; ++i) subset.append(i);
            PdfDocument::extractTextPages(this, notebook.embeddedPdf, subset, std::move(onExtracted));
        } else {
            PdfDocument::extractText(this, notebook.embeddedPdf, std::move(onExtracted));
        }
    };
    const QString route = "/api/v1/lectures/" + hash;
    http(base, route, std::nullopt, [this, hash, totalPdfPages, chunked, generation, finishIndex, extractAndUpload](QJsonObject result) {
        if (generation != epoch) return;
        if (result["pdfSha256"] != hash || !result["indexed"].isBool()) return finishIndex(false);
        if (result["indexed"].toBool() && (!chunked || result["pageCount"].toInt() >= totalPdfPages))
            return finishIndex(true);
        extractAndUpload();
    });
}

Annotation *TutorScheduler::unchanged(const Ticket &t) {
    if (t.epoch != epoch || notebook.id != t.book) return nullptr;
    for (auto &a : notebook.annotations) {
        if (a.pageId != t.page || a.anchorId != t.anchor || a.requestVersion != t.version ||
            a.anchorHash != t.hash || a.stale || busy(a)) continue;
        for (const auto &page : std::as_const(notebook.pages)) {
            if (page.id != t.page) continue;
            if (isPdfRegionAnchor(a) || Annotation::geometryHash(page.strokes,a.strokeIds)==t.hash) return &a;
        }
    }
    return nullptr;
}

QString TutorScheduler::pairCode(const Annotation &a) const {
    const auto session = sessions.value(a.anchorId);
    if (session.version != a.requestVersion || session.hash != a.anchorHash || session.base != backend() ||
        session.status != a.status || a.stale) return {};
    return session.code;
}

void TutorScheduler::pair(const Annotation &a, Paper &canvas, const QJsonObject &snapshot) {
    const auto base = backend();
    if (!transport && !validBackend(base)) return pairingChanged(a.anchorId,"离线 · 请先设置后端地址");
    const Ticket t{epoch, notebook.id, a.pageId, a.anchorId, a.anchorHash, a.requestVersion, {}};
    if (syncing(a)) return;
    if (a.pageId != canvas.property("pageId").toString() || !unchanged(t))
        return pairingChanged(a.anchorId,"请先确认当前笔迹");
    if (ensurePageRendered && canvas.sourcePagePng.isEmpty() && canvas.property("sourcePdfPage").toInt() >= 0)
        ensurePageRendered(canvas);
    const auto data = payload(notebook,a,canvas,snapshot,{});
    QJsonObject body{{"notebookId",notebook.id},{"title",notebook.title}};
    for (auto key : {"pdfSha256","sourcePdfPage","contextImageBase64","cropImageBase64","ocrLines"})
        if (data.contains(key)) body[key] = data[key];
    // Allow-list the shared snapshot. Never send desktop drafts or local retry state.
    const auto stored = a.toJson();
    QJsonObject anchor;
    for (auto key : {"anchorId","pageId","strokeIds","anchorHash","requestVersion","status","stale",
                     "tentativeText","correctedText","hint","lectureRefs","messages"})
        anchor[key] = stored[key];
    body["activeAnchor"] = anchor;
    exchanges.insert(t.anchor);
    const auto status = a.status;
    pairingChanged(t.anchor,"正在生成配对码…");
    auto receive = [this,t,base,status](QJsonObject reply){
        if (epoch != t.epoch) return;
        exchanges.remove(t.anchor);
        const auto code = reply["pairCode"].toString();
        const auto *local = unchanged(t);
        if (!local || local->status != status || base != backend())
            return pairingChanged(t.anchor,"本地已有更改，请重新配对");
        static const QRegularExpression digits("^[0-9]{6}$");
        if (!digits.match(code).hasMatch() || reply["sessionId"].toString().isEmpty() || reply["revision"].toInt()<1)
            return pairingChanged(t.anchor,"配对失败，请检查连接后重试");
        sessions[t.anchor] = {base,code,reply["sessionId"].toString(),t.hash,status,reply["revision"].toInt(),t.version};
        pairingChanged(t.anchor,"配对码已生成，仅分享给自己的设备");
    };
    ensureLecture(base, data["pdfSha256"].toString(),
                  data.contains("sourcePdfPage") ? data["sourcePdfPage"].toInt(-1) : -1,
                  [this, t, base, body, receive](bool ok) {
        if (t.epoch != epoch) return;
        if (!ok || !unchanged(t)) return receive({});
        http(base,"/api/v1/sessions/pair",body,receive);
    });
}

void TutorScheduler::sync(const Annotation &a) {
    if (syncing(a) || busy(a) || pairCode(a).isEmpty()) return;
    const Ticket t{epoch,notebook.id,a.pageId,a.anchorId,a.anchorHash,a.requestVersion,{}};
    const auto session = sessions.value(t.anchor);
    exchanges.insert(t.anchor);
    pairingChanged(t.anchor,"正在同步…");
    http(session.base,"/api/v1/sessions/"+session.code,std::nullopt,[this,t,session](QJsonObject reply){
        if (t.epoch != epoch) return;
        exchanges.remove(t.anchor);
        auto *local = unchanged(t);
        if (!local || pairCode(*local) != session.code)
            return pairingChanged(t.anchor,"本地已有更改，未覆盖，请重新配对");
        const auto revision = reply["revision"].toInt();
        if (reply["sessionId"]!=session.id || reply["pairCode"]!=session.code ||
            reply["notebookId"]!=t.book || revision<session.revision)
            return pairingChanged(t.anchor,"同步失败，请检查连接或重新配对");
        if (revision==session.revision) return pairingChanged(t.anchor,"已是最新");
        const auto remote = Annotation::fromJson(reply["activeAnchor"].toObject());
        if (!remote || remote->anchorId!=t.anchor || remote->pageId!=t.page || remote->anchorHash!=t.hash ||
            remote->strokeIds!=local->strokeIds || remote->requestVersion<t.version || remote->stale)
            return pairingChanged(t.anchor,"快照不匹配，已保留本地内容");
        const auto draft = local->draft;
        const auto region = local->region;
        *local = *remote;
        local->draft = draft;
        local->region = region;
        auto &current = sessions[t.anchor];
        current.revision = revision;
        current.version = local->requestVersion;
        current.status = local->status;
        if (changed) changed(*local);
        pairingChanged(t.anchor,"已同步接力内容");
    });
}
