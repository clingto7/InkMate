#pragma once

#include <QPointF>
#include <QSizeF>

class ViewTransform {
public:
    qreal zoom() const { return scale; }
    QPointF offset() const { return translation; }
    void set(qreal nextScale, QPointF nextOffset);
    void zoomAt(qreal factor, QPointF viewportAnchor, QPointF contentAnchor);
    void panBy(QPointF delta);
    void fit(QSizeF content, QSizeF viewport);

private:
    qreal scale = 1.0;
    QPointF translation;
};
