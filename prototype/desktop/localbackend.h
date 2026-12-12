#pragma once

#include <QObject>
#include <QProcess>
#include <QString>

class LocalBackendManager : public QObject {
public:
    explicit LocalBackendManager(QObject *parent = nullptr);
    ~LocalBackendManager() override;

    static QString defaultLocalUrl();
    static bool isManagedLocalUrl(const QString &url);
    static QString defaultDataDir();

    void syncWithBackendUrl(const QString &url);
    void stop();

private:
    struct LaunchSpec {
        QString pythonExecutable;
        QString workingDir;
        QString pythonPath;
        QString knowledgeDir;
    };

    LaunchSpec resolveLaunchSpec() const;

    QProcess *m_process = nullptr;
};
