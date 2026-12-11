#pragma once

#include "paper.h"
#include <QDir>
#include <QLockFile>

class RecoveryStore {
public:
    explicit RecoveryStore(QString rootDirectory);
    static QString defaultRootDirectory();
    QString checkpointPath(const QString &notebookId, const QString &sessionId) const;
    std::unique_ptr<QLockFile> acquire(const QString &path) const;
    bool write(const QString &path, const Notebook &notebook, const QLockFile &owner,
               const QString &sourcePath = {}, QString *error = nullptr) const;
    bool read(const QString &path, Notebook *notebook, QString *sourcePath = nullptr, QString *error = nullptr) const;
    bool remove(const QString &path, const QLockFile &owner) const;
    QStringList pending() const;
private:
    QString root;
};
