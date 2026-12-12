#pragma once
#include <QElapsedTimer>
#include <QFile>
#include <QRectF>
#include <functional>

class TrialLog {
public:
    enum Event { PenDown, PenUp, Erase, Undo, Lasso, Correction, Understood };
    bool start(const QString &directory);
    void stop();
    bool enabled() const { return file.isOpen(); }
    QString path() const { return file.fileName(); }
    void resetInk();
    void observe(Event event, const QRectF &region = {});
    std::function<void()> failed;
private:
    QFile file;
    QElapsedTimer pause, sinceErase;
    QRectF erased;
    void write(const QString &event, qint64 duration = -1);
};
