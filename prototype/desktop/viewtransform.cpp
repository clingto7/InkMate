#include "viewtransform.h"

#include <QtGlobal>

void ViewTransform::set(qreal nextScale, QPointF nextOffset) {
    scale = qBound(.25, nextScale, 4.0);
    translation = nextOffset;
}

void ViewTransform::zoomAt(qreal factor, QPointF viewportAnchor, QPointF contentAnchor) {
    const qreal nextScale = qBound(.25, scale * factor, 4.0);
    if (qFuzzyCompare(nextScale, scale)) return;
    scale = nextScale;
    translation = viewportAnchor - contentAnchor * scale;
}

void ViewTransform::panBy(QPointF delta) {
    translation += delta;
}

void ViewTransform::fit(QSizeF content, QSizeF viewport) {
    if (content.isEmpty() || viewport.isEmpty()) return;
    scale = qBound(.25, qMin(viewport.width() / content.width(), viewport.height() / content.height()), 4.0);
    translation = {(viewport.width() - content.width() * scale) / 2.0, 0};
}
