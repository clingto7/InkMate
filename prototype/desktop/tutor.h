#pragma once
#include "paper.h"
#include <QNetworkAccessManager>

// One scheduler per window. Page switches do not alter the document epoch.
class TutorScheduler : public QObject {
public:
    using Completion = std::function<void(QJsonObject)>;
    using Transport = std::function<void(QString, QJsonObject, Completion)>;
    explicit TutorScheduler(Notebook &book, Transport transport = {});
    static QString backend();
    static bool validBackend(const QString &address);
    void reset();
    void pair(const Annotation &a, Paper &canvas, const QJsonObject &snapshot);
    void sync(const Annotation &a);
    QString pairCode(const Annotation &a) const;
    bool syncing(const Annotation &a) const { return exchanges.contains(a.anchorId); }
    std::function<void(QString,QString)> pairingChanged = [](QString,QString){};
    bool busy(const Annotation &a) const { return pending.contains(a.anchorId); }
    void request(Annotation &a, Paper &canvas, const QJsonObject &snapshot,
                 QString question = {}, bool initial = false);
    static bool retarget(Annotation &a, const QList<Stroke> &ink);
    std::function<void(const Annotation &)> changed;
    std::function<void(Paper &)> ensurePageRendered;
private:
    struct Ticket {
        quint64 epoch;
        QString book, page, anchor, hash;
        int version;
        QString question;
    };
    Notebook &notebook;
    quint64 epoch = 0;
    QHash<QString, int> pending;
    QNetworkAccessManager network;
    Transport transport;
    struct Session {
        QString base, code, id, hash, status;
        int revision = 0, version = 0;
    };
    QHash<QString, Session> sessions;
    QSet<QString> exchanges;
    QSet<QString> indexed;
    using Ready = std::function<void(bool)>;
    QHash<QString, QList<Ready>> indexing;
    void http(QString base, QString route, std::optional<QJsonObject> body, Completion complete);
    void ensureLecture(QString base, QString hash, int currentPdfPage, Ready done);
    Annotation *unchanged(const Ticket &t);
    void finish(const Ticket &ticket, const QJsonObject &response);
};
