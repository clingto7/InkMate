#pragma once

#include <QPointF>
#include <QSizeF>

class ViewTransform {
public:
    qreal zoom() const { return scale; }
    void set(qreal nextScale);
    void zoomBy(qreal factor);

private:
    qreal scale = 1.0;
};
