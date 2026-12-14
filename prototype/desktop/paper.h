#pragma once
#include <QtWidgets>
#include <functional>
#include <optional>
#include "brush.h"
#include "annotation.h"
#include "triallog.h"

enum class Tool { Pen, Marker, Eraser, Lasso };

struct Sample {
    QPointF page; // Relative to the writable area, in [0,1] on each axis.
    quint64 time;
    std::optional<qreal> pressure;
    QPointF tilt;
    Qt::MouseButtons buttons;
};

struct Stroke {
    int id;
    Tool tool;
    QList<Sample> samples;
    BrushAppearance brush;
};

QRectF inkBounds(const Stroke &stroke);

inline constexpr qreal FullPaperWidth = 0;

struct NotebookPage {
    QString id;
    QSizeF millimeters{297, 210};
    QString paper = "blank";
    qreal gridSpacing = 8;
    qreal ruledSpacing = 8;
    qreal ruledWidth = 0.3;
    qreal ruledLength = FullPaperWidth;
    int sourcePdfPage = -1;
    QByteArray sourcePagePng;
    QString sourcePageCacheKey;
    QList<Stroke> strokes;
};

struct Notebook {
    QString id;
    QString title = "独立笔记";
    QByteArray embeddedPdf;
    QList<NotebookPage> pages;
    QList<Annotation> annotations;
    static Notebook create();
    QJsonObject toJson(bool includeEmbeddedPdf = true) const;
    static std::optional<Notebook> fromJson(const QJsonObject &object, QString *error = nullptr,
                                            const QByteArray *externalPdf = nullptr);
};

class Paper : public QWidget {
public:
    explicit Paper(QWidget *parent = nullptr);
    Tool tool = Tool::Pen;
    BrushAppearance brushAppearance;
    std::function<void()> changed;
    std::function<void()> inkChanged;
    std::function<void()> selected;
    std::function<void(TrialLog::Event, QRectF)> trialEvent;
    std::function<void(QPoint)> paletteRequested;
    QList<Stroke> strokes;
    QSizeF pageMillimeters{297, 210};
    QString paperStyle = "blank";
    qreal gridSpacing = 8;
    qreal ruledSpacing = 8;
    qreal ruledWidth = 0.3;
    qreal ruledLength = FullPaperWidth;
    QByteArray sourcePagePng;
    QString sourcePageCacheKey;
    QList<int> selection;
    QRectF selectedRegion;
    QString inputStatus = "等待输入";
    void apply(QEvent::Type phase, QPointF pos, Sample sample, bool eraser);
    void undo();
    void redo();
    QRectF inkArea() const;
    QRectF selectionBounds() const;
    QJsonArray readStrokes(const QList<int> &ids) const;
    QImage strokeImage(const QList<int> &ids) const;
    QImage regionImage(const QRectF &normalizedRegion) const;
    void paintForExport(QPainter &painter, const QRectF &target) const;
    int activeStrokeId() const {
        return down && (gestureTool==Tool::Pen || gestureTool==Tool::Marker) ? strokes.last().id : 0;
    }
    bool canUndo() const { return !past.isEmpty(); }
    bool canRedo() const { return !future.isEmpty(); }
    void setStrokes(const QList<Stroke> &value);
    void setDisplaySize(QSize size);
protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void tabletEvent(QTabletEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
private:
    QPointF toWidget(QPointF page) const;
    QPainterPath pathFor(const Stroke &) const;
    QRectF visualBoundsFor(const Stroke &) const;
    void paintStroke(QPainter &, const Stroke &) const;
    void paintStrokeInArea(QPainter &, const Stroke &, const QRectF &, qreal widthScale) const;
    void clearSelection();
    void remember();
    void eraseBetween(QPointF start, QPointF end);
    QList<QList<Stroke>> past, future;
    Tool gestureTool = Tool::Pen;
    QPolygonF lasso;
    QPointF lastPos;
    bool down = false;
    bool tabletMenuPressed = false;
    QElapsedTimer tabletMenuReleased;
    bool erased = false;
    int nextId = 1;
};
