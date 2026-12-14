#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QList>
#include <QObject>
#include <QSizeF>
#include <QString>
#include <functional>
#include <optional>

class QProcess;

struct PdfPageInfo {
    QSizeF sizeMillimeters;
};

struct PdfRenderedPage {
    QSizeF sizeMillimeters;
    QByteArray png;
};

class PdfRenderSession : public QObject {
public:
    explicit PdfRenderSession(QObject *parent = nullptr);
    ~PdfRenderSession() override;

    bool open(const QByteArray &pdf, QList<PdfPageInfo> *pagesOut, QString *error = nullptr);
    void close();
    bool isOpen() const;
    int pageCount() const { return m_pages.size(); }

    void requestPage(int pageIndex, bool highPriority = false);
    QByteArray renderPageSync(int pageIndex);

    std::function<void(int pageIndex, QByteArray png)> pageRendered;

private:
    void pumpNext();
    QByteArray parseRenderedLine(const QByteArray &line, int *pageIndexOut) const;

    QProcess *m_process = nullptr;
    QList<PdfPageInfo> m_pages;
    QByteArray m_readBuffer;
    QList<int> m_queue;
    int m_inFlightPage = -1;
};

class PdfDocument {
public:
    // Returns ordered {pageIndex,text} entries, or an empty array and an error.
    static void extractText(QObject *owner, const QByteArray &pdf,
                            std::function<void(QJsonArray, QString)> done);
    // Extracts only the sorted subset of pages (used for chunked indexing of large textbooks).
    static void extractTextPages(QObject *owner, const QByteArray &pdf,
                                 const QList<int> &pageIndices,
                                 std::function<void(QJsonArray, QString)> done);
    static std::optional<QList<PdfPageInfo>> inspect(const QByteArray &pdf, QString *error = nullptr);
    static std::optional<QList<PdfRenderedPage>> render(const QByteArray &pdf, QString *error = nullptr);
};
