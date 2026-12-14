#include "pdfdocument.h"

#include <QDataStream>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>

#include "privatepython.h"

namespace {
bool sendBytes(QProcess &process, const QByteArray &bytes, QString *error) {
    if (process.write(bytes) != bytes.size()) {
        if (error) *error = QStringLiteral("Could not send PDF data to the renderer");
        return false;
    }
    while (process.bytesToWrite() > 0) {
        if (!process.waitForBytesWritten(30000)) {
            if (error) {
                *error = QStringLiteral("PDF renderer stopped accepting input: %1")
                             .arg(QString::fromLocal8Bit(process.readAllStandardError()));
            }
            return false;
        }
    }
    return true;
}

bool readJsonLine(QProcess &process, QByteArray &pending, QJsonObject *object, QString *error) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 60000) {
        const int newline = pending.indexOf('\n');
        if (newline >= 0) {
            QJsonParseError parse;
            const auto document = QJsonDocument::fromJson(pending.left(newline), &parse);
            pending.remove(0, newline + 1);
            if (parse.error != QJsonParseError::NoError || !document.isObject()) {
                if (error) *error = QStringLiteral("PDF renderer returned invalid data");
                return false;
            }
            *object = document.object();
            if (!object->value(QStringLiteral("ok")).toBool()) {
                if (error) *error = object->value(QStringLiteral("error")).toString(QStringLiteral("PDF renderer failed"));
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
                *error = detail.isEmpty() ? QStringLiteral("PDF renderer exited unexpectedly") : detail;
            }
            return false;
        }
        process.waitForReadyRead(1000);
    }
    if (error) *error = QStringLiteral("PDF renderer timed out");
    return false;
}

bool parseMetadataPages(const QJsonObject &metadata, QList<PdfPageInfo> *pagesOut, QString *error) {
    const auto metadataPages = metadata.value(QStringLiteral("pages")).toArray();
    if (metadataPages.isEmpty()) {
        if (error) *error = QStringLiteral("The PDF contains no pages");
        return false;
    }
    QList<PdfPageInfo> parsed;
    parsed.reserve(metadataPages.size());
    for (const auto &entry : metadataPages) {
        const auto page = entry.toObject();
        const qreal width = page.value(QStringLiteral("widthPoints")).toDouble();
        const qreal height = page.value(QStringLiteral("heightPoints")).toDouble();
        const int rotation = page.value(QStringLiteral("rotation")).toInt(-1);
        if (width <= 0 || height <= 0 ||
            (rotation != 0 && rotation != 90 && rotation != 180 && rotation != 270)) {
            if (error) *error = QStringLiteral("The PDF contains invalid page geometry");
            return false;
        }
        parsed.append({{width * 25.4 / 72.0, height * 25.4 / 72.0}});
    }
    if (pagesOut) *pagesOut = std::move(parsed);
    return true;
}

QByteArray decodeAndValidateRenderedPage(const QJsonObject &rendered, int expectedIndex,
                                         const PdfPageInfo &info, QString *error) {
    if (rendered.value(QStringLiteral("page")).toInt(-1) != expectedIndex) {
        if (error) *error = QStringLiteral("PDF renderer returned unexpected page index");
        return {};
    }
    const auto png = QByteArray::fromBase64(rendered.value(QStringLiteral("pngBase64")).toString().toLatin1(),
                                            QByteArray::AbortOnBase64DecodingErrors);
    QImage image;
    if (png.isEmpty() || !image.loadFromData(png, "PNG")) {
        if (error) *error = QStringLiteral("PDF renderer returned an invalid page image");
        return {};
    }
    const qreal aspect = info.sizeMillimeters.width() / info.sizeMillimeters.height();
    if (image.width() <= 0 || image.height() <= 0 ||
        qAbs(qreal(image.width()) / image.height() - aspect) > .01) {
        if (error) *error = QStringLiteral("Rendered PDF page does not match its physical dimensions");
        return {};
    }
    return png;
}

void runTextExtraction(QObject *owner, const QByteArray &pdf, const QList<int> &requestedIndices,
                       bool extractAll, std::function<void(QJsonArray, QString)> done) {
    QFile script(QStringLiteral(":/inkmate/pdf_worker.py"));
    if (pdf.isEmpty() || !script.open(QIODevice::ReadOnly)) {
        QTimer::singleShot(0, owner, [done] { done({}, QStringLiteral("PDF or worker unavailable")); });
        return;
    }
    auto *worker = new QProcess(owner);
    auto *deadline = new QTimer(worker);
    deadline->setSingleShot(true);
    struct State {
        int totalCount = -1;
        QList<int> queue;
        int cursor = 0;
        QJsonArray pages;
        bool finished = false;
    };
    auto state = std::make_shared<State>();
    if (!extractAll) state->queue = requestedIndices;

    auto finish = [worker, state, done](QString error) {
        if (state->finished) return;
        state->finished = true;
        if (worker->state() != QProcess::NotRunning) worker->kill();
        worker->deleteLater();
        done(error.isEmpty() ? state->pages : QJsonArray{}, error);
    };
    QObject::connect(deadline, &QTimer::timeout, owner,
                     [finish] { finish(QStringLiteral("PDF text extraction timed out")); });
    QObject::connect(worker, &QProcess::errorOccurred, owner,
                     [worker, finish] { finish(worker->errorString()); });
    QObject::connect(worker, &QProcess::finished, owner, [finish, state](int code) {
        const bool complete = state->totalCount > 0 && state->cursor >= state->queue.size() &&
            state->pages.size() == state->queue.size();
        finish(code == 0 && complete ? QString() : QStringLiteral("Incomplete PDF text"));
    });
    QObject::connect(worker, &QProcess::started, owner, [worker, pdf] {
        QByteArray header;
        QDataStream out(&header, QIODevice::WriteOnly);
        out << quint64(pdf.size());
        worker->write(header);
        worker->write(pdf);
    });
    QObject::connect(worker, &QProcess::readyReadStandardOutput, owner,
                     [worker, state, finish, deadline, extractAll] {
        while (!state->finished && worker->canReadLine()) {
            const auto response = QJsonDocument::fromJson(worker->readLine()).object();
            if (!response[QStringLiteral("ok")].toBool())
                return finish(response[QStringLiteral("error")].toString(QStringLiteral("Invalid PDF worker reply")));
            if (state->totalCount < 0) {
                state->totalCount = response[QStringLiteral("pages")].toArray().size();
                if (!state->totalCount) return finish(QStringLiteral("Empty PDF"));
                if (extractAll) {
                    state->queue.reserve(state->totalCount);
                    for (int i = 0; i < state->totalCount; ++i) state->queue.append(i);
                } else {
                    QList<int> valid;
                    for (int idx : std::as_const(state->queue)) {
                        if (idx >= 0 && idx < state->totalCount && !valid.contains(idx))
                            valid.append(idx);
                    }
                    std::sort(valid.begin(), valid.end());
                    state->queue = std::move(valid);
                }
                if (state->queue.isEmpty()) {
                    state->cursor = 0;
                    worker->closeWriteChannel();
                    return finish({});
                }
            } else {
                const int expectedPage = state->queue.value(state->cursor, -1);
                if (response[QStringLiteral("pageIndex")].toInt(-1) != expectedPage ||
                    !response[QStringLiteral("text")].isString()) {
                    return finish(QStringLiteral("Invalid PDF page order"));
                }
                state->pages.append(QJsonObject{
                    {QStringLiteral("pageIndex"), response[QStringLiteral("pageIndex")]},
                    {QStringLiteral("text"), response[QStringLiteral("text")]},
                });
                ++state->cursor;
            }
            deadline->start(30000);
            if (state->cursor >= state->queue.size()) {
                worker->closeWriteChannel();
            } else {
                worker->write("{\"op\":\"text\",\"page\":" +
                              QByteArray::number(state->queue.at(state->cursor)) + "}\n");
            }
        }
    });
    deadline->start(30000);
    worker->start(configurePrivatePython(*worker),
                  {QStringLiteral("-u"), QStringLiteral("-c"), QString::fromUtf8(script.readAll()),
                   QStringLiteral("--stream")});
}
}  // namespace

PdfRenderSession::PdfRenderSession(QObject *parent) : QObject(parent) {}

PdfRenderSession::~PdfRenderSession() {
    close();
}

bool PdfRenderSession::isOpen() const {
    return m_process != nullptr && m_process->state() != QProcess::NotRunning;
}

bool PdfRenderSession::open(const QByteArray &pdf, QList<PdfPageInfo> *pagesOut, QString *error) {
    close();
    auto fail = [&](const QString &msg) {
        close();
        if (error) *error = msg;
        return false;
    };
    if (pdf.isEmpty()) return fail(QStringLiteral("The PDF is empty"));

    QFile workerScript(QStringLiteral(":/inkmate/pdf_worker.py"));
    if (!workerScript.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("PDF renderer is not bundled with the application"));

    m_process = new QProcess(this);
    const QString python = configurePrivatePython(*m_process);
    m_process->start(python, {QStringLiteral("-u"), QStringLiteral("-c"),
                              QString::fromUtf8(workerScript.readAll()), QStringLiteral("--stream")});
    if (!m_process->waitForStarted(10000))
        return fail(QStringLiteral("Cannot start PDF renderer: %1").arg(m_process->errorString()));

    QByteArray frame;
    QDataStream stream(&frame, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << quint64(pdf.size());
    frame += pdf;
    if (!sendBytes(*m_process, frame, error)) return false;

    QJsonObject metadata;
    if (!readJsonLine(*m_process, m_readBuffer, &metadata, error)) return false;
    if (!parseMetadataPages(metadata, &m_pages, error)) return false;
    if (pagesOut) *pagesOut = m_pages;

    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        if (!m_process) return;
        m_readBuffer += m_process->readAllStandardOutput();
        while (true) {
            const int newline = m_readBuffer.indexOf('\n');
            if (newline < 0) break;
            const QByteArray line = m_readBuffer.left(newline);
            m_readBuffer.remove(0, newline + 1);
            int pageIdx = -1;
            const QByteArray png = parseRenderedLine(line, &pageIdx);
            if (m_inFlightPage == pageIdx) m_inFlightPage = -1;
            if (!png.isEmpty() && pageIdx >= 0 && pageRendered) pageRendered(pageIdx, png);
        }
        pumpNext();
    });
    connect(m_process, &QProcess::finished, this, [this] {
        m_inFlightPage = -1;
        m_queue.clear();
    });
    return true;
}

void PdfRenderSession::close() {
    m_queue.clear();
    m_readBuffer.clear();
    m_inFlightPage = -1;
    if (!m_process) return;
    disconnect(m_process, nullptr, this, nullptr);
    if (m_process->state() != QProcess::NotRunning) {
        m_process->write("{\"op\":\"close\"}\n");
        m_process->closeWriteChannel();
        if (!m_process->waitForFinished(1500)) {
            m_process->kill();
            m_process->waitForFinished(500);
        }
    }
    delete m_process;
    m_process = nullptr;
    m_pages.clear();
}

QByteArray PdfRenderSession::parseRenderedLine(const QByteArray &line, int *pageIndexOut) const {
    if (pageIndexOut) *pageIndexOut = -1;
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(line, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) return {};
    const auto obj = doc.object();
    if (!obj.value(QStringLiteral("ok")).toBool()) return {};
    const int idx = obj.value(QStringLiteral("page")).toInt(-1);
    if (idx < 0 || idx >= m_pages.size()) return {};
    if (pageIndexOut) *pageIndexOut = idx;
    return decodeAndValidateRenderedPage(obj, idx, m_pages.at(idx), nullptr);
}

void PdfRenderSession::requestPage(int pageIndex, bool highPriority) {
    if (!isOpen() || pageIndex < 0 || pageIndex >= m_pages.size()) return;
    if (m_inFlightPage == pageIndex) return;
    m_queue.removeAll(pageIndex);
    if (highPriority) m_queue.prepend(pageIndex);
    else m_queue.append(pageIndex);
    pumpNext();
}

void PdfRenderSession::pumpNext() {
    if (!isOpen() || m_inFlightPage >= 0 || m_queue.isEmpty()) return;
    m_inFlightPage = m_queue.takeFirst();
    const QByteArray cmd = QJsonDocument(QJsonObject{
        {QStringLiteral("op"), QStringLiteral("render")},
        {QStringLiteral("page"), m_inFlightPage},
    }).toJson(QJsonDocument::Compact) + '\n';
    m_process->write(cmd);
}

QByteArray PdfRenderSession::renderPageSync(int pageIndex) {
    if (!isOpen() || pageIndex < 0 || pageIndex >= m_pages.size()) return {};
    const QSignalBlocker blocker(m_process);

    auto waitForOneLine = [&](int expectedPage) -> QByteArray {
        QJsonObject obj;
        if (!readJsonLine(*m_process, m_readBuffer, &obj, nullptr)) return {};
        const int returned = obj.value(QStringLiteral("page")).toInt(-1);
        const QByteArray png = (returned >= 0 && returned < m_pages.size())
            ? decodeAndValidateRenderedPage(obj, returned, m_pages.at(returned), nullptr)
            : QByteArray{};
        if (returned == m_inFlightPage) m_inFlightPage = -1;
        if (!png.isEmpty() && pageRendered) pageRendered(returned, png);
        return returned == expectedPage ? png : QByteArray{};
    };

    if (m_inFlightPage == pageIndex) {
        const QByteArray png = waitForOneLine(pageIndex);
        pumpNext();
        return png;
    }
    if (m_inFlightPage >= 0) {
        waitForOneLine(m_inFlightPage);
    }

    m_queue.removeAll(pageIndex);
    m_inFlightPage = pageIndex;
    const QByteArray cmd = QJsonDocument(QJsonObject{
        {QStringLiteral("op"), QStringLiteral("render")},
        {QStringLiteral("page"), pageIndex},
    }).toJson(QJsonDocument::Compact) + '\n';
    if (!sendBytes(*m_process, cmd, nullptr)) {
        m_inFlightPage = -1;
        return {};
    }
    const QByteArray result = waitForOneLine(pageIndex);
    pumpNext();
    return result;
}

std::optional<QList<PdfPageInfo>> PdfDocument::inspect(const QByteArray &pdf, QString *error) {
    PdfRenderSession session;
    QList<PdfPageInfo> pages;
    if (!session.open(pdf, &pages, error)) return {};
    session.close();
    return pages;
}

std::optional<QList<PdfRenderedPage>> PdfDocument::render(const QByteArray &pdf, QString *error) {
    PdfRenderSession session;
    QList<PdfPageInfo> infos;
    if (!session.open(pdf, &infos, error)) return {};

    QList<PdfRenderedPage> result;
    result.reserve(infos.size());
    for (int index = 0; index < infos.size(); ++index) {
        const QByteArray png = session.renderPageSync(index);
        if (png.isEmpty()) {
            if (error) *error = QStringLiteral("PDF renderer failed on page %1").arg(index + 1);
            return {};
        }
        result.append({infos.at(index).sizeMillimeters, png});
    }
    session.close();
    return result;
}

void PdfDocument::extractText(QObject *owner, const QByteArray &pdf,
                              std::function<void(QJsonArray, QString)> done) {
    runTextExtraction(owner, pdf, {}, true, std::move(done));
}

void PdfDocument::extractTextPages(QObject *owner, const QByteArray &pdf,
                                   const QList<int> &pageIndices,
                                   std::function<void(QJsonArray, QString)> done) {
    runTextExtraction(owner, pdf, pageIndices, false, std::move(done));
}
