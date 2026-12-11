#include "viewtransform.h"

#include <QtGlobal>

void ViewTransform::set(qreal nextScale) {
    scale = qBound(.25, nextScale, 4.0);
}

void ViewTransform::zoomBy(qreal factor) {
    scale = qBound(.25, scale * factor, 4.0);
}
