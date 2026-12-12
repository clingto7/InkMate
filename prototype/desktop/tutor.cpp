#include "tutor.h"
#include <QNetworkReply>
#include <QHostAddress>
#include <limits>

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
    if (!region.isValid())
        for (const auto &stroke : std::as_const(canvas.strokes))
            if (a.strokeIds.contains(stroke.id)) region |= inkBounds(stroke);
    const auto area = region.adjusted(-.015,-.015,.015,.015);
    const auto crop = QRectF(area.x()*page.width(),area.y()*page.height(),
                             area.width()*page.width(),area.height()*page.height()).toAlignedRect();
    body["cropImageBase64"] = pngBase64(page.copy(crop.intersected(page.rect())));
    return body;
}

TutorScheduler::TutorScheduler(Notebook &book, Transport send)
    : notebook(book), transport(std::move(send)) {}

void TutorScheduler::reset() {
    ++epoch;
    pending.clear();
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
    if (Annotation::geometryHash(canvas.strokes,a.strokeIds) != a.anchorHash) {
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
    QString base = qEnvironmentVariable("INKMATE_BACKEND_URL").trimmed();
    while (base.endsWith('/')) base.chop(1);
    const QString route = question.isEmpty() ? "/api/v1/tutor/margin-note" : "/api/v1/tutor/discuss";
    const QUrl url(base + route);
    const bool local = url.host() == "localhost" || QHostAddress(url.host()).isLoopback();
    if (!transport && (url.host().isEmpty() || !url.isValid() ||
        (url.scheme() != "https" && !(local && url.scheme() == "http")))) {
        complete({});
        return;
    }
    const auto body = payload(notebook, a, canvas, snapshot, question);
    if (transport) return transport(route, body, complete);
    QNetworkRequest req(url);
    req.setTransferTimeout(45000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = network.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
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
        for (const auto &page : std::as_const(notebook.pages))
            if (page.id == t.page) a.stale = Annotation::geometryHash(page.strokes, a.strokeIds) != t.hash;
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
