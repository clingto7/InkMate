#include "privatepython.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#ifndef OCR_PYTHON
#define OCR_PYTHON "python3"
#endif

QString configurePrivatePython(QProcess &process) {
    const auto appDir=QCoreApplication::applicationDirPath();
    QString runtime;
#ifdef Q_OS_MACOS
    runtime=QDir(appDir).filePath("../Resources/ocr-runtime");
    const auto executable=QDir(runtime).filePath("bin/python3");
#elif defined(Q_OS_WIN)
    runtime=QDir(appDir).filePath("ocr-runtime");
    const auto executable=QDir(runtime).filePath("python.exe");
#elif defined(Q_OS_LINUX)
    runtime=QDir(appDir).filePath("../lib/inkmate/ocr-runtime");
    const auto executable=QDir(runtime).filePath("bin/python3");
#endif
    const auto bundled=QFileInfo(executable);
    if (!bundled.isExecutable())
        return qEnvironmentVariable("INKMATE_OCR_PYTHON",QStringLiteral(OCR_PYTHON));

    const auto cache=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/ocr-runtime";
    QDir().mkpath(cache);
    auto environment=QProcessEnvironment::systemEnvironment();
    environment.insert("HOME",cache);
    environment.insert("PYTHONPATH",QDir(runtime).filePath("site-packages"));
    process.setProcessEnvironment(environment);
    return bundled.canonicalFilePath();
}
