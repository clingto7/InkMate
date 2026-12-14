#include "recovery.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

namespace {
constexpr qsizetype kRecoveryPdfBlobThreshold = 1024 * 1024;
}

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
    QJsonObject envelope{{"format", "inkmate-recovery"}, {"version", 1}, {"sourcePath", sourcePath}};
    if (notebook.embeddedPdf.size() >= kRecoveryPdfBlobThreshold) {
        const QString blobSha = QString::fromLatin1(
            QCryptographicHash::hash(notebook.embeddedPdf, QCryptographicHash::Sha256).toHex());
        const QString blobDir = QDir(root).filePath(QStringLiteral("blobs"));
        if (!directory.mkpath(blobDir)) {
            if (error) *error = "Cannot create recovery blob directory";
            return false;
        }
        const QString blobPath = QDir(blobDir).filePath(blobSha + QStringLiteral(".pdf"));
        const QFileInfo blobInfo(blobPath);
        if (!blobInfo.exists() || blobInfo.size() != notebook.embeddedPdf.size()) {
            QSaveFile blobFile(blobPath);
            if (!blobFile.open(QIODevice::WriteOnly) ||
                blobFile.write(notebook.embeddedPdf) != notebook.embeddedPdf.size() ||
                !blobFile.commit()) {
                if (error) *error = blobFile.errorString();
                return false;
            }
        }
        envelope.insert(QStringLiteral("version"), 2);
        envelope.insert(QStringLiteral("pdfBlobSha256"), blobSha);
        envelope.insert(QStringLiteral("notebook"), notebook.toJson(false));
    } else {
        envelope.insert(QStringLiteral("notebook"), notebook.toJson(true));
    }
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
    const int version = envelope.value("version").toInt();
    if (envelope.value("format").toString() != "inkmate-recovery" || (version != 1 && version != 2)) {
        if (error) *error = "Unsupported recovery format";
        return false;
    }
    QByteArray externalPdf;
    if (version == 2) {
        const QString blobSha = envelope.value("pdfBlobSha256").toString();
        static const QRegularExpression shaRe("\\A[0-9a-fA-F]{64}\\z");
        if (!shaRe.match(blobSha).hasMatch()) {
            if (error) *error = "Invalid recovery PDF blob checksum";
            return false;
        }
        QFile blobFile(QDir(root).filePath(QStringLiteral("blobs/") + blobSha + QStringLiteral(".pdf")));
        if (!blobFile.open(QIODevice::ReadOnly)) {
            if (error) *error = blobFile.errorString();
            return false;
        }
        externalPdf = blobFile.readAll();
    }
    QString notebookError;
    const auto loaded = Notebook::fromJson(envelope.value("notebook").toObject(), &notebookError,
                                           externalPdf.isEmpty() ? nullptr : &externalPdf);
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
    const bool removed = QFile::remove(path);
    const QDir blobDir(QDir(root).filePath(QStringLiteral("blobs")));
    if (blobDir.exists()) {
        QSet<QString> referenced;
        const QDir rootDir(root);
        for (const QString &name : rootDir.entryList({"*.recovery.json"}, QDir::Files)) {
            QFile entry(rootDir.filePath(name));
            if (!entry.open(QIODevice::ReadOnly)) continue;
            const auto doc = QJsonDocument::fromJson(entry.readAll()).object();
            const QString sha = doc.value("pdfBlobSha256").toString();
            if (!sha.isEmpty()) referenced.insert(sha + QStringLiteral(".pdf"));
        }
        for (const QString &blobName : blobDir.entryList({"*.pdf"}, QDir::Files)) {
            if (!referenced.contains(blobName)) QFile::remove(blobDir.filePath(blobName));
        }
    }
    return removed;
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
