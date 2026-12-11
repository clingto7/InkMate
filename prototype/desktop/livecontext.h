#pragma once
#include "paper.h"
#include <QLocalServer>
#include <QLocalSocket>

class LiveContext : public QObject {
public:
    explicit LiveContext(Paper *paper);
    ~LiveContext() override;
    void inkChanged();
    void setPaper(Paper *canvas);
    QJsonObject snapshot() const;
    QString error() const { return failure; }
    std::function<void()> statusChanged;
private:
    struct Line {
        QList<int> ids;
        QList<qsizetype> sizes;
        QRectF bounds;
        QString text;
        QJsonValue score;
    };
    Paper *paper;
    QLocalServer server;
    QProcess worker;
    quint64 updateNumber = 0;
    QElapsedTimer retryDelay;
    QTimer pause, deadline, publish, timeout;
    QList<Line> previous, batch;
    QList<qsizetype> requested;
    quint64 revision = 0, batchRevision = 0, recognizedRevision = 0;
    bool busy = false;
    QString failure;
    QList<Line> groupLines() const;
    void recognize();
    void receive();
    void commitBatch();
    void fail(const QString &message);
    void notify();
    void broadcast();
};

int readAgentContext(const QString &pid, bool watch);
