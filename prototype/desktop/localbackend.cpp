#include "localbackend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QUrl>

namespace {
constexpr quint16 kLocalBackendPort = 8787;

bool isLoopbackPortOpen(quint16 port) {
    QTcpSocket probe;
    probe.connectToHost(QHostAddress::LocalHost, port);
    if (probe.waitForConnected(150)) {
        probe.disconnectFromHost();
        return true;
    }
    return false;
}
}  // namespace

LocalBackendManager::LocalBackendManager(QObject *parent) : QObject(parent) {}

LocalBackendManager::~LocalBackendManager() {
    stop();
}

QString LocalBackendManager::defaultLocalUrl() {
    return QStringLiteral("http://127.0.0.1:8787");
}

bool LocalBackendManager::isManagedLocalUrl(const QString &url) {
    QString trimmed = url.trimmed();
    while (trimmed.endsWith('/')) trimmed.chop(1);
    const QUrl parsed(trimmed, QUrl::StrictMode);
    if (!parsed.isValid() || parsed.scheme() != QLatin1String("http")) return false;
    const QString host = parsed.host().toLower();
    const int port = parsed.port(80);
    return (host == QLatin1String("127.0.0.1") || host == QLatin1String("localhost")) &&
           port == kLocalBackendPort;
}

QString LocalBackendManager::defaultDataDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
           QStringLiteral("/backend-data");
}

LocalBackendManager::LaunchSpec LocalBackendManager::resolveLaunchSpec() const {
    const QString appDir = QCoreApplication::applicationDirPath();

    // 1. Self-contained app bundle layout (macOS / Linux / Windows).
#ifdef Q_OS_MACOS
    const QString bundleBackend = QDir(appDir).cleanPath(appDir + QStringLiteral("/../Resources/tutor-backend"));
    const QString bundleOcrPython = QDir(appDir).cleanPath(appDir + QStringLiteral("/../Resources/ocr-runtime/bin/python3"));
    const QString bundleOcrSite = QDir(appDir).cleanPath(appDir + QStringLiteral("/../Resources/ocr-runtime/site-packages"));
#elif defined(Q_OS_WIN)
    const QString bundleBackend = QDir(appDir).cleanPath(appDir + QStringLiteral("/tutor-backend"));
    const QString bundleOcrPython = QDir(appDir).cleanPath(appDir + QStringLiteral("/ocr-runtime/python.exe"));
    const QString bundleOcrSite = QDir(appDir).cleanPath(appDir + QStringLiteral("/ocr-runtime/site-packages"));
#else
    const QString bundleBackend = QDir(appDir).cleanPath(appDir + QStringLiteral("/../lib/inkmate/tutor-backend"));
    const QString bundleOcrPython = QDir(appDir).cleanPath(appDir + QStringLiteral("/../lib/inkmate/ocr-runtime/bin/python3"));
    const QString bundleOcrSite = QDir(appDir).cleanPath(appDir + QStringLiteral("/../lib/inkmate/ocr-runtime/site-packages"));
#endif
    if (QFileInfo::exists(bundleBackend + QStringLiteral("/app/main.py")) &&
        QFileInfo(bundleOcrPython).isExecutable()) {
        const QString backendSite = bundleBackend + QStringLiteral("/site-packages");
        QStringList pyPaths{bundleBackend};
        if (QFileInfo::exists(backendSite)) pyPaths.prepend(backendSite);
        if (QFileInfo::exists(bundleOcrSite)) pyPaths.append(bundleOcrSite);
        return {
            bundleOcrPython,
            bundleBackend,
            pyPaths.join(QDir::listSeparator()),
            bundleBackend + QStringLiteral("/knowledge"),
        };
    }

    // 2. Development checkout fallback: explicit env or walk up to locate backend/app/main.py.
    const QString explicitDir = qEnvironmentVariable("INKMATE_BACKEND_DIR").trimmed();
    QStringList roots;
    if (!explicitDir.isEmpty()) roots.append(explicitDir);
    for (QString probe : {appDir, QDir::currentPath()}) {
        QDir dir(probe);
        for (int depth = 0; depth < 6; ++depth) {
            roots.append(dir.filePath(QStringLiteral("backend")));
            if (!dir.cdUp()) break;
        }
    }
    for (const QString &candidate : roots) {
        if (!QFileInfo::exists(candidate + QStringLiteral("/app/main.py"))) continue;
        QString venvPython = candidate + QStringLiteral("/.venv/bin/python");
        if (!QFileInfo(venvPython).isExecutable()) venvPython = candidate + QStringLiteral("/.venv/Scripts/python.exe");
        if (!QFileInfo(venvPython).isExecutable()) continue;
        return {
            venvPython,
            candidate,
            candidate,
            candidate + QStringLiteral("/knowledge"),
        };
    }
    return {};
}

void LocalBackendManager::syncWithBackendUrl(const QString &url) {
    if (!isManagedLocalUrl(url)) {
        stop();
        return;
    }
    if (m_process && m_process->state() != QProcess::NotRunning) return;
    if (isLoopbackPortOpen(kLocalBackendPort)) return;

    const LaunchSpec spec = resolveLaunchSpec();
    if (spec.pythonExecutable.isEmpty() || spec.workingDir.isEmpty()) return;

    const QString dataDir = qEnvironmentVariable("INKMATE_DATA_DIR").trimmed().isEmpty()
        ? defaultDataDir()
        : qEnvironmentVariable("INKMATE_DATA_DIR").trimmed();
    QDir().mkpath(dataDir);

    const QString cacheHome =
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/tutor-backend");
    QDir().mkpath(cacheHome);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("HOME"), cacheHome);
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    env.insert(QStringLiteral("INKMATE_DATA_DIR"), dataDir);
    if (qEnvironmentVariable("INKMATE_KNOWLEDGE_DIR").trimmed().isEmpty() &&
        QFileInfo::exists(spec.knowledgeDir)) {
        env.insert(QStringLiteral("INKMATE_KNOWLEDGE_DIR"), spec.knowledgeDir);
    }
    if (!spec.pythonPath.isEmpty()) {
        env.insert(QStringLiteral("PYTHONPATH"), spec.pythonPath);
    }

    if (!m_process) m_process = new QProcess(this);
    m_process->setProcessEnvironment(env);
    m_process->setWorkingDirectory(spec.workingDir);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setStandardOutputFile(dataDir + QStringLiteral("/backend.log"), QIODevice::Truncate);

    m_process->start(
        spec.pythonExecutable,
        {
            QStringLiteral("-m"),
            QStringLiteral("uvicorn"),
            QStringLiteral("app.main:app"),
            QStringLiteral("--host"),
            QStringLiteral("127.0.0.1"),
            QStringLiteral("--port"),
            QString::number(kLocalBackendPort),
        });
}

void LocalBackendManager::stop() {
    if (!m_process || m_process->state() == QProcess::NotRunning) return;
    m_process->terminate();
    if (!m_process->waitForFinished(1500)) {
        m_process->kill();
        m_process->waitForFinished(500);
    }
}
