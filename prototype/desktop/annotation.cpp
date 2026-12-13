#include "annotation.h"
#include "paper.h"
#include <algorithm>

QString Annotation::geometryHash(const QList<Stroke> &strokes, const QList<int> &ids) {
    // Canonical bytes: compact JSON of [tool, [[x,y],...]] entries in stroke ID order.
    // Only the desktop computes this token. Time, pressure and viewport are irrelevant.
    QSet<int> wanted(ids.cbegin(), ids.cend());
    QMap<int, const Stroke *> ordered;
    for (const auto &stroke : strokes)
        if (wanted.contains(stroke.id)) ordered.insert(stroke.id, &stroke);
    if (ordered.isEmpty() || ordered.size() != ids.size()) return {};
    QJsonArray geometry;
    for (const Stroke *stroke : std::as_const(ordered)) {
        QJsonArray points;
        for (const auto &sample : stroke->samples)
            points.append(QJsonArray{sample.page.x(), sample.page.y()});
        geometry.append(QJsonArray{stroke->tool == Tool::Marker ? "marker" : "pen", points});
    }
    const auto bytes = QJsonDocument(geometry).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString Annotation::regionHash(int sourcePdfPage, const QRectF &region) {
    if (!region.isValid()) return {};
    const QJsonArray spec{"pdf-region", sourcePdfPage, qRound(region.x() * 10000),
                          qRound(region.y() * 10000), qRound(region.width() * 10000),
                          qRound(region.height() * 10000)};
    const auto bytes = QJsonDocument(spec).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QJsonObject Annotation::toJson() const {
    QJsonArray ids, refs, history;
    for (int id : strokeIds) ids.append(id);
    for (const auto &ref : lectureRefs)
        refs.append(QJsonObject{{"pageIndex", ref.pageIndex}, {"label", ref.label}, {"snippet", ref.snippet}});
    for (const auto &msg : messages)
        history.append(QJsonObject{{"id", msg.id}, {"role", msg.role}, {"text", msg.text},
                                   {"createdAt", msg.createdAt}, {"source", msg.source}});
    QJsonObject result{{"anchorId", anchorId}, {"pageId", pageId}, {"strokeIds", ids}, {"anchorHash", anchorHash},
            {"requestVersion", requestVersion}, {"status", status}, {"stale", stale},
            {"tentativeText", tentativeText}, {"correctedText", correctedText ? QJsonValue(*correctedText) : QJsonValue::Null},
            {"hint", hint}, {"lectureRefs", refs}, {"messages", history}};
    if (!draft.isEmpty()) result["draft"] = draft;
    if (retryPending) result["retryPending"] = true;
    if (retryQuestion) result["retryQuestion"] = true;
    if (region.isValid()) result["region"] = QJsonArray{region.x(), region.y(), region.width(), region.height()};
    return result;
}

std::optional<Annotation> Annotation::fromJson(const QJsonObject &o) {
    Annotation a;
    a.anchorId = o["anchorId"].toString();
    a.pageId = o["pageId"].toString();
    a.anchorHash = o["anchorHash"].toString();
    a.requestVersion = o["requestVersion"].toInt();
    a.status = o["status"].toString();
    static const QRegularExpression digest("\\A[0-9a-fA-F]{64}\\z");
    if (QUuid(a.anchorId).isNull() || a.pageId.isEmpty() || !digest.match(a.anchorHash).hasMatch() ||
        a.requestVersion < 1 || (a.status != "open" && a.status != "understood") ||
        !o["stale"].isBool() || !o["tentativeText"].isString() || !o["hint"].isString() ||
        (o.contains("lectureRefs") && !o["lectureRefs"].isArray()) ||
        (o.contains("messages") && !o["messages"].isArray())) return {};

    const auto box = o["region"].toArray();
    if (box.size() == 4) a.region = QRectF(box[0].toDouble(), box[1].toDouble(), box[2].toDouble(), box[3].toDouble());
    for (const auto id : o["strokeIds"].toArray()) {
        if (!id.isDouble() || id.toDouble() != id.toInt()) return {};
        a.strokeIds.append(id.toInt());
    }
    std::sort(a.strokeIds.begin(), a.strokeIds.end());
    if ((a.strokeIds.isEmpty() && (!a.region.isValid() || a.region.width() <= 0 || a.region.height() <= 0)) ||
        std::adjacent_find(a.strokeIds.cbegin(), a.strokeIds.cend()) != a.strokeIds.cend()) return {};
    a.stale = o["stale"].toBool();
    a.draft = o["draft"].toString();
    a.retryPending = o["retryPending"].toBool();
    a.retryQuestion = a.retryPending && o["retryQuestion"].toBool();
    a.tentativeText = o["tentativeText"].toString();
    const auto corrected = o["correctedText"];
    if (corrected.isString()) a.correctedText = corrected.toString();
    else if (!corrected.isUndefined() && !corrected.isNull()) return {};
    a.hint = o["hint"].toString();
    for (const auto value : o["lectureRefs"].toArray()) {
        const auto ref = value.toObject();
        if (ref["pageIndex"].toInt(-1) < 0 || !ref["label"].isString() || !ref["snippet"].isString()) return {};
        a.lectureRefs.append({ref["pageIndex"].toInt(), ref["label"].toString(), ref["snippet"].toString()});
    }
    QSet<QString> seen;
    for (const auto value : o["messages"].toArray()) {
        const auto m = value.toObject();
        DiscussionMessage msg{m["id"].toString(), m["role"].toString(), m["text"].toString(),
                              m["createdAt"].toString(), m["source"].toString()};
        const auto timestamp = QDateTime::fromString(msg.createdAt, Qt::ISODate);
        if (msg.id.isEmpty() || seen.contains(msg.id) || !m["text"].isString() ||
            !timestamp.isValid() || timestamp.timeSpec() == Qt::LocalTime || timestamp.offsetFromUtc() != 0 ||
            (msg.role != "learner" && msg.role != "tutor") ||
            (msg.source != "desktop" && msg.source != "android")) return {};
        seen.insert(msg.id);
        a.messages.append(msg);
    }
    return a;
}
