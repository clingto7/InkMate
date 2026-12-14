#include "paper.h"
#include <QCryptographicHash>
#include <QCache>
#include <QUuid>
#include <cmath>

static QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
static QCache<QString,QImage> &pdfPageCache() {
    static QCache<QString,QImage> cache;
    static const bool configured = (cache.setMaxCost(96 * 1024), true);
    Q_UNUSED(configured);
    return cache;
}
static QString toolName(Tool tool) { return tool == Tool::Marker ? "marker" : "pen"; }
static std::optional<Tool> parseTool(const QString &name) {
    if (name == "pen") return Tool::Pen;
    if (name == "marker") return Tool::Marker;
    return {};
}
Notebook Notebook::create() {
    Notebook n; n.id = newId();
    NotebookPage p; p.id = newId(); n.pages.append(p); return n;
}
QJsonObject Notebook::toJson(bool includeEmbeddedPdf) const {
    QJsonArray pageArray;
    for (const auto &page : pages) {
        QJsonArray strokeArray;
        for (const auto &stroke : page.strokes) {
            QJsonArray samples;
            for (const auto &sample : stroke.samples) samples.append(QJsonObject{
                {"x",sample.page.x()},{"y",sample.page.y()},{"timeMs",qint64(sample.time)},
                {"pressure",sample.pressure ? QJsonValue(*sample.pressure) : QJsonValue(QJsonValue::Null)},
                {"tiltX",sample.tilt.x()},{"tiltY",sample.tilt.y()},{"buttons",int(sample.buttons)}});
            auto strokeJson=QJsonObject{{"id",stroke.id},{"tool",toolName(stroke.tool)},
                                         {"brush",stroke.brush.toJson()},{"samples",samples}};
            strokeArray.append(strokeJson);
        }
        pageArray.append(QJsonObject{{"id",page.id},{"widthMm",page.millimeters.width()},
            {"heightMm",page.millimeters.height()},{"paper",page.paper},{"gridSpacingMm",page.gridSpacing},
            {"ruledSpacingMm",page.ruledSpacing},{"ruledLineWidthMm",page.ruledWidth},
            {"ruledLengthMm",page.ruledLength == FullPaperWidth ? page.millimeters.width() : page.ruledLength},
            {"ruledFullWidth",page.ruledLength == FullPaperWidth},
            {"sourcePdfPage",page.sourcePdfPage},
            {"strokes",strokeArray}});
    }
    const QByteArray pdfHash = embeddedPdf.isEmpty() ? QByteArray() :
        QCryptographicHash::hash(embeddedPdf, QCryptographicHash::Sha256).toHex();
    QJsonArray notes;
    for (const auto &annotation : annotations) notes.append(annotation.toJson());
    return {{"format","inkmate-notebook"},{"version",3},{"annotations",notes},{"id",id},{"title",title},
        {"sourcePdfBase64", includeEmbeddedPdf ? QString::fromLatin1(embeddedPdf.toBase64()) : QString()},
        {"sourcePdfSha256",QString::fromLatin1(pdfHash)},{"pages",pageArray}};
}
std::optional<Notebook> Notebook::fromJson(const QJsonObject &o, QString *error, const QByteArray *externalPdf) {
    auto fail = [&](QString message)->std::optional<Notebook>{ if(error)*error=message; return {}; };
    const int version = o.value("version").toInt();
    if (o.value("format").toString()!="inkmate-notebook" || (version < 1 || version > 3))
        return fail("Unsupported notebook format or version");
    Notebook n; n.id=o.value("id").toString(); n.title=o.value("title").toString();
    if (version >= 2) {
        if (externalPdf && !externalPdf->isEmpty()) {
            n.embeddedPdf = *externalPdf;
        } else {
            const auto encoded = o.value("sourcePdfBase64").toString().toLatin1();
            n.embeddedPdf = QByteArray::fromBase64(encoded, QByteArray::AbortOnBase64DecodingErrors);
            if (!encoded.isEmpty() && n.embeddedPdf.isEmpty()) return fail("Invalid embedded PDF data");
        }
        const auto expectedHash = o.value("sourcePdfSha256").toString().toLatin1();
        const auto actualHash = n.embeddedPdf.isEmpty() ? QByteArray() :
            QCryptographicHash::hash(n.embeddedPdf, QCryptographicHash::Sha256).toHex();
        if (expectedHash != actualHash) return fail("Embedded PDF checksum does not match");
    }
    if(n.id.isEmpty() || !o.value("pages").isArray() || o.value("pages").toArray().isEmpty()) return fail("Notebook has no pages or identity");
    QSet<QString> ids;
    for(const auto &value:o.value("pages").toArray()) {
        const auto p=value.toObject(); NotebookPage page;
        page.id=p.value("id").toString(); page.millimeters={p.value("widthMm").toDouble(),p.value("heightMm").toDouble()};
        page.paper=p.value("paper").toString(); page.gridSpacing=p.value("gridSpacingMm").toDouble(8);
        page.ruledSpacing=p.value("ruledSpacingMm").toDouble(page.gridSpacing);
        page.ruledWidth=p.value("ruledLineWidthMm").toDouble(.3);
        page.ruledLength=p.value("ruledLengthMm").toDouble(page.millimeters.width());
        page.sourcePdfPage = version >= 2 ? p.value("sourcePdfPage").toInt(-1) : -1;
        if(page.id.isEmpty() || ids.contains(page.id) || page.millimeters.width()<=0 || page.millimeters.height()<=0 ||
           (page.paper!="blank" && page.paper!="ruled" && page.paper!="grid") || page.sourcePdfPage < -1 ||
           page.gridSpacing<=0 || page.ruledSpacing<=0 || page.ruledWidth<=0 || page.ruledLength<=0 ||
           (page.sourcePdfPage >= 0 && n.embeddedPdf.isEmpty())) return fail("Invalid page metadata");
        if (p.value("ruledFullWidth").toBool() || !p.contains("ruledLengthMm"))
            page.ruledLength = FullPaperWidth;
        ids.insert(page.id);
        for(const auto &sv:p.value("strokes").toArray()) {
            auto so=sv.toObject(); auto parsed=parseTool(so.value("tool").toString());
            if(!parsed || !so.value("samples").isArray()) return fail("Invalid stroke");
            Stroke stroke{so.value("id").toInt(),*parsed,{},BrushAppearance::fromJson(so.value("brush").toObject(),*parsed)};
            for(const auto &pv:so.value("samples").toArray()) {
                auto s=pv.toObject(); const qreal x=s.value("x").toDouble(), y=s.value("y").toDouble();
                if(x<0 || x>1 || y<0 || y>1) return fail("Stroke sample outside page");
                QJsonValue pressure=s.value("pressure");
                stroke.samples.append({{x,y},quint64(s.value("timeMs").toInteger()),pressure.isDouble()?std::optional<qreal>(pressure.toDouble()):std::nullopt,
                    {s.value("tiltX").toDouble(),s.value("tiltY").toDouble()},Qt::MouseButtons(s.value("buttons").toInt())});
            }
            if(!stroke.samples.isEmpty()) page.strokes.append(stroke);
        }
        n.pages.append(page);
    }
    if (version == 3 && o.contains("annotations")) {
        if (!o["annotations"].isArray()) return fail("Invalid notebook annotations");
        QSet<QString> anchors;
        QHash<QString, QSet<int>> ink;
        for (const auto &page : std::as_const(n.pages)) {
            auto &pageIds = ink[page.id];
            for (const auto &stroke : page.strokes) pageIds.insert(stroke.id);
        }
        for (const auto value : o["annotations"].toArray()) {
            auto a = Annotation::fromJson(value.toObject());
            if (!a || !ids.contains(a->pageId) || anchors.contains(a->anchorId))
                return fail(QString("Invalid annotation at index %1").arg(n.annotations.size()));
            anchors.insert(a->anchorId);
            // Erasure must not make an otherwise valid discussion unreadable.
            for (int strokeId : a->strokeIds)
                if (!ink[a->pageId].contains(strokeId)) a->stale = true;
            n.annotations.append(*a);
        }
    }
    return n;
}

Paper::Paper(QWidget *parent) : QWidget(parent) {
    setMinimumSize(420, 297);
    setCursor(Qt::CrossCursor);
    setProperty("sourcePdfPage", -1);
}

QRectF Paper::inkArea() const {
    const QSizeF sheet = pageMillimeters.scaled(QSizeF(size()), Qt::KeepAspectRatio);
    return {(width()-sheet.width())/2, (height()-sheet.height())/2, sheet.width(), sheet.height()};
}
void Paper::setDisplaySize(QSize size) {
    setMinimumSize(size);
    resize(size);
}
void Paper::setStrokes(const QList<Stroke> &value) { strokes=value; past.clear(); future.clear(); nextId=1; for(const auto &s:strokes) nextId=qMax(nextId,s.id+1); update(); }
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
QRectF Paper::visualBoundsFor(const Stroke &s) const {
    qreal maxWidth=s.brush.width;
    if(s.brush.pressureSensitive) for(const auto &sample:s.samples) {
        const qreal pressure=qBound<qreal>(0,sample.pressure.value_or(.45),1);
        maxWidth=qMax(maxWidth,s.brush.width*(.35+1.3*pressure));
    }
    return pathFor(s).boundingRect().adjusted(-maxWidth/2-1,-maxWidth/2-1,maxWidth/2+1,maxWidth/2+1);
}
void Paper::paintStroke(QPainter &p, const Stroke &s) const {
    paintStrokeInArea(p, s, inkArea(), 1.0);
}
void Paper::paintStrokeInArea(QPainter &p, const Stroke &s, const QRectF &area, qreal widthScale) const {
    const qreal opacity=s.tool==Tool::Marker?.43:1.0;
    QColor color=s.brush.color;
    color.setAlphaF(color.alphaF()*opacity);
    QPainterPath outline;
    outline.setFillRule(Qt::WindingFill);
    QList<QPointF> centers; QList<qreal> radii;
    for(const auto &sample:s.samples) {
        centers.append({area.left()+sample.page.x()*area.width(), area.top()+sample.page.y()*area.height()});
        const qreal pressure=qBound<qreal>(0,sample.pressure.value_or(.45),1);
        radii.append(s.brush.width*widthScale*(s.brush.pressureSensitive?.35+1.3*pressure:1.0)/2);
    }
    if(centers.size()==1) {
        outline.addEllipse(centers.first(),radii.first(),radii.first());
    } else if(!s.brush.pressureSensitive) {
        QPainterPath centerline(centers.first());
        for(qsizetype i=1;i<centers.size();++i) centerline.lineTo(centers[i]);
        QPainterPathStroker stroker; stroker.setWidth(s.brush.width*widthScale);
        stroker.setCapStyle(Qt::RoundCap); stroker.setJoinStyle(Qt::RoundJoin);
        outline=stroker.createStroke(centerline);
    } else {
        // Match the clockwise winding of the sample discs so overlaps stay filled.
        for (qsizetype i=1; i<centers.size(); ++i) {
            const QPointF delta = centers[i] - centers[i-1];
            const qreal length = std::hypot(delta.x(), delta.y());
            if (length == 0) continue;
            const QPointF normal(-delta.y()/length, delta.x()/length);
            const QPointF startOffset = normal * radii[i-1];
            const QPointF endOffset = normal * radii[i];
            outline.addPolygon(QPolygonF{centers[i-1]-startOffset, centers[i]-endOffset,
                                         centers[i]+endOffset, centers[i-1]+startOffset});
            outline.closeSubpath();
        }
        for(qsizetype i=0;i<centers.size();++i) outline.addEllipse(centers[i],radii[i],radii[i]);
    }
    p.fillPath(outline,color);
}
void Paper::paintForExport(QPainter &p, const QRectF &target) const {
    if (target.isEmpty() || pageMillimeters.width() <= 0 || pageMillimeters.height() <= 0) return;
    p.save();
    p.setClipRect(target);
    p.fillRect(target, QColor("#fffdf8"));
    if (!sourcePagePng.isEmpty()) {
        QImage background;
        if (background.loadFromData(sourcePagePng, "PNG")) {
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(target, background);
        }
    } else if (paperStyle == "grid") {
        const qreal stepX = gridSpacing * target.width() / pageMillimeters.width();
        const qreal stepY = gridSpacing * target.height() / pageMillimeters.height();
        p.setPen(QPen(QColor("#e4e6dc"), qMax<qreal>(.2, target.width()/pageMillimeters.width()*.264583)));
        if (stepX > 0 && stepY > 0) {
            for (qreal y = target.top()+stepY; y < target.bottom(); y += stepY)
                p.drawLine(QPointF(target.left(), y), QPointF(target.right(), y));
            for (qreal x = target.left()+stepX; x < target.right(); x += stepX)
                p.drawLine(QPointF(x, target.top()), QPointF(x, target.bottom()));
        }
    } else if (paperStyle == "ruled") {
        const qreal spacing = ruledSpacing * target.height() / pageMillimeters.height();
        const qreal length = ruledLength == FullPaperWidth ? target.width() : ruledLength * target.width() / pageMillimeters.width();
        const qreal lineWidth = ruledWidth * target.width() / pageMillimeters.width();
        p.setPen(QPen(QColor("#e4e6dc"), qMax<qreal>(.2, lineWidth)));
        if (spacing > 0 && length > 0)
            for (qreal y = target.top()+spacing; y < target.bottom(); y += spacing)
                p.drawLine(QPointF(target.left(), y), QPointF(qMin(target.right(), target.left()+length), y));
    }
    p.setRenderHint(QPainter::Antialiasing);
    const qreal widthScale = target.width()/pageMillimeters.width() * (25.4/96.0);
    for (const auto &stroke : strokes) paintStrokeInArea(p, stroke, target, widthScale);
    p.restore();
}
QRectF Paper::selectionBounds() const {
    if (!selection.isEmpty()) {
        QRectF result;
        for (const auto &s : strokes) if (selection.contains(s.id))
            result = result.united(visualBoundsFor(s));
        return result;
    }
    if (selectedRegion.isValid() && selectedRegion.width() > 0 && selectedRegion.height() > 0) {
        const auto area = inkArea();
        return QRectF(area.left() + selectedRegion.x() * area.width(),
                      area.top() + selectedRegion.y() * area.height(),
                      selectedRegion.width() * area.width(),
                      selectedRegion.height() * area.height());
    }
    return {};
}
QImage Paper::strokeImage(const QList<int> &ids) const {
    QRectF bounds;
    for (const auto &s : strokes) if (ids.contains(s.id)) bounds |= visualBoundsFor(s);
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
QImage Paper::regionImage(const QRectF &normalizedRegion) const {
    if (!normalizedRegion.isValid() || normalizedRegion.width() <= 0 || normalizedRegion.height() <= 0)
        return {};
    QImage page(pageMillimeters.scaled(1600, 1600, Qt::KeepAspectRatio).toSize(), QImage::Format_RGB32);
    if (page.isNull()) return {};
    QPainter painter(&page);
    paintForExport(painter, page.rect());
    painter.end();
    const auto area = normalizedRegion.adjusted(-.015, -.015, .015, .015);
    const auto crop = QRectF(area.x() * page.width(), area.y() * page.height(),
                             area.width() * page.width(), area.height() * page.height()).toAlignedRect();
    return page.copy(crop.intersected(page.rect()));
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
        result.append(QJsonObject{{"id",s.id},{"tool",s.tool==Tool::Marker?"marker":"pen"},
                                  {"brush",s.brush.toJson()},{"samples",samples}});
    }
    return result;
}
void Paper::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const auto ink = inkArea();
    p.fillRect(rect(), QColor("#e9ece5"));
    p.fillRect(ink, QColor("#fffdf8"));
    QImage *pdfBackground = nullptr;
    if (!sourcePagePng.isEmpty() && !sourcePageCacheKey.isEmpty()) {
        auto &cache = pdfPageCache();
        pdfBackground = cache.object(sourcePageCacheKey);
        if (!pdfBackground) {
            QImage decoded;
            if (decoded.loadFromData(sourcePagePng, "PNG")) {
                const int cost = qMax(1, int((decoded.sizeInBytes() + 1023) / 1024));
                cache.insert(sourcePageCacheKey, new QImage(std::move(decoded)), cost);
                pdfBackground = cache.object(sourcePageCacheKey);
            }
        }
    }
    if (pdfBackground) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(ink, *pdfBackground);
    } else if (const auto src = property("sourcePdfPage"); src.isValid() && src.toInt() >= 0) {
        p.setPen(QColor("#8c968e"));
        p.drawText(ink, Qt::AlignCenter,
                   QString("正在渲染讲义第 %1 页…").arg(src.toInt() + 1));
    } else if (paperStyle=="grid") {
        p.setPen(QPen(QColor("#e4e6dc"),1));
        const qreal requestedStepX=gridSpacing*ink.width()/pageMillimeters.width();
        const qreal requestedStepY=gridSpacing*ink.height()/pageMillimeters.height();
        if (std::isfinite(requestedStepX) && std::isfinite(requestedStepY) &&
            requestedStepX>=2 && requestedStepY>=2) {
            const int stepX=qRound(qMin<qreal>(10000,requestedStepX));
            const int stepY=qRound(qMin<qreal>(10000,requestedStepY));
            for (int y=qRound(ink.top()+stepY);y<ink.bottom();y+=stepY) p.drawLine(QPointF(ink.left(),y),QPointF(ink.right(),y));
            for(int x=qRound(ink.left()+stepX);x<ink.right();x+=stepX) p.drawLine(QPointF(x,ink.top()),QPointF(x,ink.bottom()));
        }
    } else if (paperStyle=="ruled") {
        const qreal requestedSpacing=ruledSpacing*ink.height()/pageMillimeters.height();
        const qreal requestedLength=ruledLength == FullPaperWidth ? ink.width() : ruledLength*ink.width()/pageMillimeters.width();
        const qreal requestedWidth=ruledWidth*ink.width()/pageMillimeters.width();
        if (std::isfinite(requestedSpacing) && std::isfinite(requestedLength) &&
            std::isfinite(requestedWidth) && requestedSpacing>=2 &&
            requestedLength>0 && requestedWidth>0) {
            const int spacing=qRound(qMin<qreal>(10000,requestedSpacing));
            const int length=qRound(qBound<qreal>(1,requestedLength,ink.width()));
            p.setPen(QPen(QColor("#e4e6dc"),qBound<qreal>(1,requestedWidth,100)));
            for(int y=qRound(ink.top()+spacing);y<ink.bottom();y+=spacing)
                p.drawLine(QPointF(ink.left(),y),QPointF(ink.left()+length,y));
        }
    }
    p.setRenderHint(QPainter::Antialiasing);
    for (const auto &s : strokes) paintStroke(p,s);
    p.setPen(QPen(QColor("#38816e"),1.4,Qt::DashLine));
    p.setBrush(QColor(70,151,121,22));
    if (!selection.isEmpty() || (selectedRegion.isValid() && selectedRegion.width() > 0 && selectedRegion.height() > 0))
        p.drawRoundedRect(selectionBounds(),5,5);
    if (!lasso.isEmpty()) p.drawPolygon(lasso);
}
void Paper::clearSelection() {
    selection.clear();
    selectedRegion = {};
    if (selected) selected();
}
void Paper::remember() {
    past.append(strokes);
    if (past.size()>40) past.removeFirst();
    future.clear();
}
void Paper::undo() {
    if (down || past.isEmpty()) return;
    if (trialEvent) trialEvent(TrialLog::Undo, {});
    future.append(strokes); strokes=past.takeLast();
    clearSelection(); update(); if (inkChanged) inkChanged(); if (changed) changed();
}
void Paper::redo() {
    if (down || future.isEmpty()) return;
    past.append(strokes); strokes=future.takeLast();
    clearSelection(); update(); if (inkChanged) inkChanged(); if (changed) changed();
}
QRectF inkBounds(const Stroke &stroke) {
    QRectF bounds;
    for (const auto &sample : stroke.samples)
        bounds |= QRectF(sample.page, QSizeF(.00001, .00001));
    return bounds;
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
        if (trialEvent) trialEvent(TrialLog::Erase, inkBounds(strokes[i]));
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
            if (trialEvent) trialEvent(TrialLog::PenDown, {});
            remember(); strokes.append({nextId++,gestureTool,{},brushAppearance});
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
        if (trialEvent && (gestureTool==Tool::Pen || gestureTool==Tool::Marker))
            trialEvent(TrialLog::PenUp, inkBounds(strokes.last()));
        if (gestureTool==Tool::Lasso) {
            QPainterPath region;
            region.addPolygon(lasso); region.closeSubpath();
            for (const auto &s : strokes) if (region.intersects(pathFor(s))) selection.append(s.id);
            const auto src = property("sourcePdfPage");
            if (selection.isEmpty() && (!sourcePagePng.isEmpty() || (src.isValid() && src.toInt() >= 0)) && r.width() > 0 && r.height() > 0) {
                const QRectF box = region.boundingRect().intersected(r);
                if (box.width() >= 12 && box.height() >= 12) {
                    selectedRegion = QRectF((box.left() - r.left()) / r.width(),
                                            (box.top() - r.top()) / r.height(),
                                            box.width() / r.width(),
                                            box.height() / r.height());
                }
            }
            if (trialEvent) trialEvent(TrialLog::Lasso, {});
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
