#include "paper.h"

Paper::Paper(QWidget *parent) : QWidget(parent) {
    setMinimumSize(420, 290);
    setCursor(Qt::CrossCursor);
    // Editable example: y = x, drawn as ordinary strokes.
    const QList<QPolygonF> example = {
        {{.13,.22},{.145,.25},{.16,.22}}, {{.16,.22},{.14,.28},{.13,.285}},
        {{.19,.233},{.225,.233}}, {{.19,.249},{.225,.249}},
        {{.253,.222},{.283,.258}}, {{.282,.222},{.251,.26}}
    };
    for (const auto &line : example) {
        Stroke s{nextId++, Tool::Pen, {}};
        for (auto p : line) s.samples.append({p, quint64(s.samples.size()*12), {}, {}, Qt::NoButton});
        strokes.append(s);
    }
}

QRectF Paper::inkArea() const {
    // The logical sheet keeps its aspect ratio when the discussion panel opens.
    const auto scale = qMin((width()-194)/800.0, (height()-28)/540.0);
    return {18, 12, 800*scale, 540*scale};
}
QPointF Paper::toWidget(QPointF p) const {
    const auto r = inkArea();
    return {r.left()+p.x()*r.width(), r.top()+p.y()*r.height()};
}
QPainterPath Paper::pathFor(const Stroke &s) const {
    QPainterPath path(toWidget(s.samples.first().page));
    for (const auto &sample : s.samples) path.lineTo(toWidget(sample.page));
    if (path.elementCount()==1) path.lineTo(path.currentPosition()+QPointF(.1,0));
    return path;
}
void Paper::paintStroke(QPainter &p, const Stroke &s) const {
    if (s.tool == Tool::Marker) {
        p.setPen(QPen(QColor(246,192,62,110), 12, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(pathFor(s));
        return;
    }
    QPointF prev = toWidget(s.samples.first().page);
    for (const auto &point : s.samples) {
        p.setPen(QPen(QColor("#243e3c"), 1.4 + 2.4*point.pressure.value_or(.45), Qt::SolidLine, Qt::RoundCap));
        const auto next = toWidget(point.page);
        if (next == prev) p.drawPoint(next);
        else p.drawLine(prev,next);
        prev = next;
    }
}
QRectF Paper::selectionBounds() const {
    QRectF result;
    for (const auto &s : strokes) if (selection.contains(s.id))
        result = result.united(pathFor(s).boundingRect().adjusted(-6,-6,6,6));
    return result;
}
QImage Paper::strokeImage(const QList<int> &ids) const {
    QRectF bounds;
    for (const auto &s : strokes) if (ids.contains(s.id))
        bounds |= pathFor(s).boundingRect().adjusted(-6,-6,6,6);
    const QRect crop = bounds.toAlignedRect();
    if (crop.isEmpty()) return {};
    QImage image(crop.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(-crop.topLeft());
    for (const auto &s : strokes) if (ids.contains(s.id)) paintStroke(painter,s);
    return image;
}
QJsonArray Paper::readStrokes(const QList<int> &ids) const {
    QJsonArray result;
    const QSet<int> wanted(ids.cbegin(),ids.cend());
    for (const auto &s : strokes) {
        if (!wanted.contains(s.id)) continue;
        QJsonArray samples;
        for (const auto &p : s.samples) {
            samples.append(QJsonObject{{"x",p.page.x()},{"y",p.page.y()},{"timeMs",qint64(p.time)},
                {"pressure",p.pressure ? QJsonValue(*p.pressure) : QJsonValue(QJsonValue::Null)},
                {"tiltX",p.tilt.x()},{"tiltY",p.tilt.y()},{"buttons",int(p.buttons)}});
        }
        result.append(QJsonObject{{"id",s.id},{"tool",s.tool==Tool::Marker?"marker":"pen"},{"samples",samples}});
    }
    return result;
}
void Paper::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto ink = inkArea();
    const QRectF sheet(0, 0, ink.right()+176, ink.bottom()+16);
    p.fillRect(rect(), QColor("#e9ece5"));
    p.fillRect(sheet, QColor("#fffdf8"));
    p.setPen(QPen(QColor("#e4e6dc"),1));
    for (int y=42;y<ink.bottom();y+=32) p.drawLine(QPointF(18,y),QPointF(sheet.right()-12,y));
    p.setPen(QColor("#d2bcb4"));
    p.drawLine(QPointF(ink.right()+8,0),QPointF(ink.right()+8,sheet.bottom()));
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto &s : strokes) paintStroke(p,s);
    p.setPen(QPen(QColor("#38816e"),1.4,Qt::DashLine));
    p.setBrush(QColor(70,151,121,22));
    if (!selection.isEmpty()) p.drawRoundedRect(selectionBounds(),5,5);
    if (!lasso.isEmpty()) p.drawPolygon(lasso);
}
void Paper::clearSelection() {
    selection.clear();
    if (selected) selected();
}
void Paper::remember() {
    past.append(strokes);
    if (past.size()>40) past.removeFirst();
    future.clear();
}
void Paper::undo() {
    if (down || past.isEmpty()) return;
    future.append(strokes); strokes=past.takeLast();
    clearSelection(); update(); if (inkChanged) inkChanged(); if (changed) changed();
}
void Paper::redo() {
    if (down || future.isEmpty()) return;
    past.append(strokes); strokes=future.takeLast();
    clearSelection(); update(); if (inkChanged) inkChanged(); if (changed) changed();
}
void Paper::eraseBetween(QPointF from, QPointF to) {
    QPainterPath motion(from);
    motion.lineTo(to==from ? to+QPointF(.1,0) : to);
    QPainterPathStroker eraser;
    eraser.setWidth(13);
    const auto area=eraser.createStroke(motion);
    for (qsizetype i=strokes.size(); i-->0;) {
        if (!area.intersects(pathFor(strokes[i]))) continue;
        if (!erased) { remember(); erased=true; clearSelection(); }
        strokes.removeAt(i);
    }
}
void Paper::apply(QEvent::Type phase, QPointF pos, Sample sample, bool eraser) {
    const auto r=inkArea();
    if (phase==QEvent::TabletPress) {
        if (down || !r.contains(pos)) return;
        down=true; erased=false; lastPos=pos; gestureTool=eraser ? Tool::Eraser : tool;
        if (gestureTool==Tool::Lasso) { clearSelection(); lasso.clear(); }
        if (gestureTool==Tool::Pen || gestureTool==Tool::Marker) {
            remember(); strokes.append({nextId++,gestureTool,{}});
        }
    }
    if (!down) return;
    pos.setX(qBound(r.left(),pos.x(),r.right()));
    pos.setY(qBound(r.top(),pos.y(),r.bottom()));
    sample.page={(pos.x()-r.left())/r.width(),(pos.y()-r.top())/r.height()};
    const auto countBefore = strokes.size();
    if (gestureTool==Tool::Eraser) eraseBetween(lastPos,pos);
    else if (gestureTool==Tool::Lasso) lasso.append(pos);
    else strokes.last().samples.append(sample);
    lastPos=pos;
    if (phase==QEvent::TabletRelease) {
        down=false;
        if (gestureTool==Tool::Lasso) {
            QPainterPath region;
            region.addPolygon(lasso); region.closeSubpath();
            for (const auto &s : strokes) if (region.intersects(pathFor(s))) selection.append(s.id);
            lasso.clear(); if (selected) selected();
        }
    }
    if (inkChanged && (gestureTool==Tool::Pen || gestureTool==Tool::Marker || strokes.size()!=countBefore))
        inkChanged();
    update(); if (changed) changed();
}
void Paper::mousePressEvent(QMouseEvent *e) {
    if (e->button()!=Qt::LeftButton) return;
    inputStatus="鼠标"; apply(QEvent::TabletPress,e->position(),{{},e->timestamp(),{}, {},e->buttons()},false);
}
void Paper::mouseMoveEvent(QMouseEvent *e) {
    if (e->buttons().testFlag(Qt::LeftButton))
        apply(QEvent::TabletMove,e->position(),{{},e->timestamp(),{}, {},e->buttons()},false);
}
void Paper::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button()==Qt::LeftButton)
        apply(QEvent::TabletRelease,e->position(),{{},e->timestamp(),{}, {},e->buttons()},false);
}
void Paper::tabletEvent(QTabletEvent *e) {
    e->accept();
    if (e->button()==Qt::RightButton) {
        if (e->type()==QEvent::TabletPress) tabletMenuPressed = !down;
        if (e->type()==QEvent::TabletRelease) {
            const bool showMenu = tabletMenuPressed && !down;
            tabletMenuPressed = false;
            tabletMenuReleased.start();
            if (showMenu && paletteRequested) paletteRequested(e->globalPosition().toPoint());
        }
        return;
    }
    if (e->type()!=QEvent::TabletMove && e->button()!=Qt::LeftButton) return;
    if (e->type()==QEvent::TabletMove && !down) return;
    inputStatus=QString("笔  ·  压感 %1  ·  倾角 %2°, %3°").arg(e->pressure(),0,'f',2).arg(e->xTilt()).arg(e->yTilt());
    apply(e->type(),e->position(),{{},e->timestamp(),e->pressure(),{e->xTilt(),e->yTilt()},e->buttons()},
          e->pointerType()==QPointingDevice::PointerType::Eraser);
}
void Paper::contextMenuEvent(QContextMenuEvent *e) {
    e->accept();
    // Some tablet drivers also deliver a mouse context event for the same barrel click.
    if (e->reason()==QContextMenuEvent::Mouse &&
        (down || tabletMenuPressed || (tabletMenuReleased.isValid() &&
         tabletMenuReleased.elapsed()<QApplication::doubleClickInterval()))) return;
    if (paletteRequested) paletteRequested(e->globalPos());
}
