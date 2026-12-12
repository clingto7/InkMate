#pragma once
#include "paper.h"
#include <QNetworkAccessManager>

// One scheduler per window. Page switches do not alter the document epoch.
class TutorScheduler : public QObject {
public:
    using Completion = std::function<void(QJsonObject)>;
    using Transport = std::function<void(QString, QJsonObject, Completion)>;
    explicit TutorScheduler(Notebook &book, Transport transport = {});
    void reset();
    bool busy(const Annotation &a) const { return pending.contains(a.anchorId); }
    void request(Annotation &a, Paper &canvas, const QJsonObject &snapshot,
                 QString question = {}, bool initial = false);
    static bool retarget(Annotation &a, const QList<Stroke> &ink);
    std::function<void(const Annotation &)> changed;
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
    void finish(const Ticket &ticket, const QJsonObject &response);
};
