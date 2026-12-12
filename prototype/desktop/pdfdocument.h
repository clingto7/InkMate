#pragma once

#include <QImage>
#include <QSizeF>
#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>
#include <functional>
#include <QJsonArray>

struct PdfRenderedPage {
    QSizeF sizeMillimeters;
    QByteArray png;
};

class PdfDocument {
public:
    // Returns ordered {pageIndex,text} entries, or an empty array and an error.
    static void extractText(QObject *owner, const QByteArray &pdf,
                            std::function<void(QJsonArray, QString)> done);
    static std::optional<QList<PdfRenderedPage>> render(const QByteArray &pdf, QString *error = nullptr);
};
