#pragma once

#include <QProcess>
#include <QString>

// Select the packaged interpreter when present and configure its private
// import path and writable per-user model cache. Returns the dev fallback
// otherwise. Caller starts the returned executable.
QString configurePrivatePython(QProcess &process);
bool bundledOcrRuntimeAvailable();
