#include "pdfdocument.h"

#include <QDataStream>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QElapsedTimer>

#ifdef INKMATE_HAS_PRIVATE_PYTHON
#include "privatepython.h"
#else
#ifndef OCR_PYTHON
#define OCR_PYTHON "python3"
#endif
// Temporary development-test fallback until the packaged runtime helper is merged.
static QString configurePrivatePython(QProcess &) {
    return qEnvironmentVariable("INKMATE_OCR_PYTHON", QStringLiteral(OCR_PYTHON));
}
#endif

static bool sendBytes(QProcess &process, const QByteArray &bytes, QString *error) {
    if (process.write(bytes) != bytes.size()) {
        if (error) *error = "Could not send PDF data to the renderer";
        return false;
    }
    while (process.bytesToWrite() > 0) {
        if (!process.waitForBytesWritten(30000)) {
            if (error) *error = QString("PDF renderer stopped accepting input: %1").arg(QString::fromLocal8Bit(process.readAllStandardError()));
            return false;
        }
    }
    return true;
}

static bool readJsonLine(QProcess &process, QByteArray &pending, QJsonObject *object, QString *error) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 60000) {
        const int newline = pending.indexOf('\n');
        if (newline >= 0) {
            QJsonParseError parse;
            const auto document = QJsonDocument::fromJson(pending.left(newline), &parse);
            pending.remove(0, newline + 1);
            if (parse.error != QJsonParseError::NoError || !document.isObject()) {
                if (error) *error = "PDF renderer returned invalid data";
                return false;
            }
            *object = document.object();
            if (!object->value("ok").toBool()) {
                if (error) *error = object->value("error").toString("PDF renderer failed");
                return false;
            }
            return true;
        }
        pending += process.readAllStandardOutput();
        if (pending.contains('\n')) continue;
        if (process.state() == QProcess::NotRunning) {
            pending += process.readAllStandardOutput();
            if (pending.contains('\n')) continue;
            if (error) {
                const auto detail = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
                *error = detail.isEmpty() ? "PDF renderer exited unexpectedly" : detail;
            }
            return false;
        }
        process.waitForReadyRead(1000);
    }
    if (error) *error = "PDF renderer timed out";
    return false;
}

std::optional<QList<PdfRenderedPage>> PdfDocument::render(const QByteArray &pdf, QString *error) {
    auto fail = [&](QString message) -> std::optional<QList<PdfRenderedPage>> {
        if (error) *error = std::move(message);
        return {};
    };
    if (pdf.isEmpty()) return fail("The PDF is empty");

    QFile workerScript(":/inkmate/pdf_worker.py");
    if (!workerScript.open(QIODevice::ReadOnly)) return fail("PDF renderer is not bundled with the application");

    QProcess process;
    const QString python = configurePrivatePython(process);
    process.start(python, {"-u", "-c", QString::fromUtf8(workerScript.readAll()), "--stream"});
    if (!process.waitForStarted(10000))
        return fail(QString("Cannot start PDF renderer: %1").arg(process.errorString()));

    QByteArray frame;
    QDataStream stream(&frame, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << quint64(pdf.size());
    frame += pdf;
    if (!sendBytes(process, frame, error)) {
        process.kill();
        process.waitForFinished();
        return {};
    }

    QByteArray pending;
    QJsonObject metadata;
    if (!readJsonLine(process, pending, &metadata, error)) {
        process.kill();
        process.waitForFinished();
        return {};
    }
    const auto metadataPages = metadata.value("pages").toArray();
    if (metadataPages.isEmpty()) {
        process.kill();
        process.waitForFinished();
        return fail("The PDF contains no pages");
    }

    QList<PdfRenderedPage> result;
    result.reserve(metadataPages.size());
    for (qsizetype index = 0; index < metadataPages.size(); ++index) {
        const auto page = metadataPages[index].toObject();
        const qreal width = page.value("widthPoints").toDouble();
        const qreal height = page.value("heightPoints").toDouble();
        const int rotation = page.value("rotation").toInt(-1);
        if (width <= 0 || height <= 0 || (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270)) {
            process.kill();
            process.waitForFinished();
            return fail("The PDF contains invalid page geometry");
        }
        const QByteArray request = QJsonDocument(QJsonObject{{"op", "render"}, {"page", int(index)}})
                                       .toJson(QJsonDocument::Compact) + '\n';
        if (!sendBytes(process, request, error)) {
            process.kill();
            process.waitForFinished();
            return {};
        }
        QJsonObject rendered;
        if (!readJsonLine(process, pending, &rendered, error) || rendered.value("page").toInt(-1) != index) {
            process.kill();
            process.waitForFinished();
            return {};
        }
        const auto png = QByteArray::fromBase64(rendered.value("pngBase64").toString().toLatin1(),
                                                QByteArray::AbortOnBase64DecodingErrors);
        QImage image;
        if (png.isEmpty() || !image.loadFromData(png, "PNG")) {
            process.kill();
            process.waitForFinished();
            return fail("PDF renderer returned an invalid page image");
        }
        const qreal aspect = (width / height);
        if (image.width() <= 0 || image.height() <= 0 ||
            qAbs(qreal(image.width()) / image.height() - aspect) > .01) {
            process.kill();
            process.waitForFinished();
            return fail("Rendered PDF page does not match its physical dimensions");
        }
        result.append({{width * 25.4 / 72.0, height * 25.4 / 72.0}, png});
    }

    sendBytes(process, QJsonDocument(QJsonObject{{"op", "close"}}).toJson(QJsonDocument::Compact) + '\n', nullptr);
    process.closeWriteChannel();
    if (!process.waitForFinished(10000)) process.kill();
    return result;
}
