#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QRectF>
#include <optional>

struct Stroke;

struct LectureRef {
    int pageIndex = -1; // Zero-based source PDF page, independent of inserted notebook pages.
    QString label;
    QString snippet;
};

struct DiscussionMessage {
    QString id;
    QString role;
    QString text;
    QString createdAt;
    QString source;
};

struct Annotation {
    QString anchorId;
    QString pageId;
    QList<int> strokeIds;
    QString anchorHash;
    int requestVersion = 1;
    QString status = "open";
    bool stale = false;
    // Desktop-only state: never included in the tutor request as metadata.
    QString draft;
    bool retryPending = false;
    bool retryQuestion = false;
    QRectF region;
    QString tentativeText;
    std::optional<QString> correctedText;
    QString hint;
    QList<LectureRef> lectureRefs;
    QList<DiscussionMessage> messages;

    QJsonObject toJson() const;
    static std::optional<Annotation> fromJson(const QJsonObject &object);
    static QString geometryHash(const QList<Stroke> &strokes, const QList<int> &ids);
    static QString regionHash(int sourcePdfPage, const QRectF &region);
};
