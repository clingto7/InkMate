#include "triallog.h"
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

bool TrialLog::start(const QString &directory) {
    stop();
    if (!QDir().mkpath(directory)) return false;
    file.setFileName(QDir(directory).filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + ".jsonl"));
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner);
}

void TrialLog::resetInk() {
    pause.invalidate();
    sinceErase.invalidate();
    erased = {};
}

void TrialLog::stop() {
    file.close();
    resetInk();
}

void TrialLog::write(const QString &event, qint64 duration) {
    QJsonObject row{{"event", event}, {"timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
    if (duration >= 0) row["durationMs"] = duration;
    const auto bytes = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
    if (file.write(bytes) != bytes.size() || !file.flush()) {
        stop();
        if (failed) failed();
    }
}

void TrialLog::observe(Event event, const QRectF &region) {
    if (!enabled()) return;
    switch (event) {
    case PenDown:
        if (pause.isValid()) write("pause", pause.elapsed());
        pause.invalidate();
        break;
    case PenUp:
        pause.start();
        // Compare only in memory, on the same page, within 30 seconds.
        if (sinceErase.isValid() && sinceErase.elapsed() <= 30000 && erased.intersects(region)) {
            sinceErase.invalidate();
            write("rewrite");
        }
        break;
    case Erase:
        erased = region.adjusted(-.015,-.015,.015,.015);
        sinceErase.start();
        write("erase");
        break;
    case Undo: resetInk(); write("undo"); break;
    case Lasso: write("lasso"); break;
    case Correction: write("correction"); break;
    case Understood: write("understood"); break;
    }
}
