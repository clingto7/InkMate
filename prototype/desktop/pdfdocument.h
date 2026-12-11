#pragma once

#include <QImage>
#include <QSizeF>
#include <QByteArray>
#include <QList>
#include <QString>
#include <optional>

struct PdfRenderedPage {
    QSizeF sizeMillimeters;
    QByteArray png;
};

class PdfDocument {
public:
    static std::optional<QList<PdfRenderedPage>> render(const QByteArray &pdf, QString *error = nullptr);
};
