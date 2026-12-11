#include "recovery.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

RecoveryStore::RecoveryStore(QString rootDirectory) : root(QDir::cleanPath(std::move(rootDirectory))) {}

QString RecoveryStore::defaultRootDirectory() {
    const QByteArray overridePath = qgetenv("INKMATE_RECOVERY_DIR");
    if (!overridePath.isEmpty()) return QString::fromLocal8Bit(overridePath);
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/recovery";
}

QString RecoveryStore::checkpointPath(const QString &notebookId, const QString &sessionId) const {
    const QString safeId = QString(notebookId).replace(QRegularExpression("[^A-Za-z0-9-]"), "_");
    const QString safeSession = QString(sessionId).replace(QRegularExpression("[^A-Za-z0-9-]"), "_");
    return QDir(root).filePath(QString("%1-%2.recovery.json").arg(safeId, safeSession));
}

std::unique_ptr<QLockFile> RecoveryStore::acquire(const QString &path) const {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return {};
    auto lock = std::make_unique<QLockFile>(path + ".lock");
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) return {};
    return lock;
}

bool RecoveryStore::write(const QString &path, const Notebook &notebook, const QLockFile &owner,
                          const QString &sourcePath, QString *error) const {
    const QString expectedLock = QFileInfo(path + ".lock").absoluteFilePath();
    if (!owner.isLocked() || QFileInfo(owner.fileName()).absoluteFilePath() != expectedLock) {
        if (error) *error = "Recovery checkpoint is not owned by this session";
        return false;
    }
    QDir directory;
    if (!directory.mkpath(QFileInfo(path).absolutePath())) {
        if (error) *error = "Cannot create recovery directory";
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    const QJsonObject envelope{{"format", "inkmate-recovery"}, {"version", 1},
        {"sourcePath", sourcePath}, {"notebook", notebook.toJson()}};
    const QByteArray bytes = QJsonDocument(envelope).toJson(QJsonDocument::Compact);
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        if (error) *error = file.errorString();
        return false;
    }
    return true;
}

bool RecoveryStore::read(const QString &path, Notebook *notebook, QString *sourcePath, QString *error) const {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return false;
    }
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) *error = parse.errorString();
        return false;
    }
    const auto envelope = doc.object();
    if (envelope.value("format").toString() != "inkmate-recovery" || envelope.value("version").toInt() != 1) {
        if (error) *error = "Unsupported recovery format";
        return false;
    }
    QString notebookError;
    const auto loaded = Notebook::fromJson(envelope.value("notebook").toObject(), &notebookError);
    if (!loaded) {
        if (error) *error = notebookError;
        return false;
    }
    if (notebook) *notebook = *loaded;
    if (sourcePath) *sourcePath = envelope.value("sourcePath").toString();
    return true;
}

bool RecoveryStore::remove(const QString &path, const QLockFile &owner) const {
    const QString expectedLock = QFileInfo(path + ".lock").absoluteFilePath();
    if (!owner.isLocked() || QFileInfo(owner.fileName()).absoluteFilePath() != expectedLock) return false;
    return QFile::remove(path);
}

QStringList RecoveryStore::pending() const {
    QDir directory(root);
    QStringList candidates = directory.entryList({"*.recovery.json"}, QDir::Files, QDir::Time | QDir::Reversed);
    QStringList available;
    for (const auto &candidate : candidates) {
        const QString path = directory.absoluteFilePath(candidate);
        auto lock = acquire(path);
        if (lock) available.append(path);
    }
    return available;
}
