#include "../paper.h"
#include <QtTest>
#include <QTemporaryDir>

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setOrganizationName("InkMate"); app.setApplicationName("InkMate focused brush test");
    QTemporaryDir settingsDir, notebookDir;
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,settingsDir.path());

    BrushPanel panel;
    auto *width=panel.findChild<QDoubleSpinBox*>("brushWidth");
    auto *pressure=panel.findChild<QCheckBox*>("brushPressure");
    auto *color=panel.findChild<QPushButton*>("brushColor");
    auto *presets=panel.findChild<QComboBox*>("brushPresets");
    auto *name=panel.findChild<QLineEdit*>("brushPresetName");
    auto *save=panel.findChild<QPushButton*>("saveBrushPreset");
    if(!width || !pressure || !color || !presets || !name || !save) return 1;
    QTimer::singleShot(0,[&]{
        if(auto *dialog=qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
            dialog->setCurrentColor(QColor("#e05080")); dialog->accept();
        }
    });
    color->click(); app.processEvents();
    width->setValue(32); pressure->setChecked(false);
    name->setText("Wide marker"); save->click();
    panel.setTool(Tool::Marker);
    presets->setCurrentText("Wide marker");
    const auto marker=panel.appearance(Tool::Marker);
    if(marker.width!=32 || marker.pressureSensitive || marker.color!=QColor("#e05080")) return 2;
    BrushPanel restarted;
    if(restarted.findChild<QComboBox*>("brushPresets")->findText("Wide marker")<0) return 3;

    Paper paper;
    paper.resize(900,620);
    paper.pageMillimeters={297,210};
    Stroke stroke{1,Tool::Marker,{},marker};
    stroke.samples={{{.2,.5},1,.1,{},{}},{{.4,.5},2,.9,{},{}},{{.6,.5},3,.1,{},{}}};
    paper.setStrokes({stroke});
    QImage rendered(paper.size(),QImage::Format_ARGB32_Premultiplied); rendered.fill(Qt::white);
    paper.render(&rendered);
    const auto area=paper.inkArea();
    const auto centerPixel=[&](qreal x){return rendered.pixelColor(qRound(area.left()+x*area.width()),qRound(area.top()+.5*area.height()));};
    const auto straight=centerPixel(.30), joint=centerPixel(.40);
    if(qAbs(straight.red()-joint.red())>3 || qAbs(straight.green()-joint.green())>3 ||
       qAbs(straight.blue()-joint.blue())>3) return 4;
    BrushAppearance pressureBrush; pressureBrush.color=QColor("#243e3c");
    pressureBrush.width=20; pressureBrush.pressureSensitive=true;
    Stroke pressureStroke{2,Tool::Pen,{},pressureBrush};
    pressureStroke.samples={{{.2,.3},4,.1,{},{}},{{.4,.3},5,.9,{},{}},{{.6,.3},6,.9,{},{}}};
    paper.setStrokes({pressureStroke}); rendered.fill(Qt::white); paper.render(&rendered);
    const auto countInkAt=[&](qreal x){
        int count=0; const int px=qRound(area.left()+x*area.width());
        for(int y=qRound(area.top()+.2*area.height());y<qRound(area.top()+.4*area.height());++y)
            if(rendered.pixelColor(px,y).lightness()<150) ++count;
        return count;
    };
    const int lightInk=countInkAt(.25), heavyInk=countInkAt(.55);
    if(lightInk+8>=heavyInk) { qWarning()<<"pressure widths"<<lightInk<<heavyInk; return 13; }
    // A dense sampling joint must retain ink at the center, even on a retraced line.
    pressureStroke.samples.append({{.4,.3},7,.6,{},{}});
    paper.setStrokes({pressureStroke});
    paper.render(&rendered);
    for (qreal x : {.2,.3,.4,.5,.6}) {
        if (rendered.pixelColor(qRound(area.left()+x*area.width()),
                                qRound(area.top()+.3*area.height())).lightness()>=150) return 14;
    }
    Paper portrait;
    portrait.resize(420,594);
    portrait.pageMillimeters={210,297};
    for (const QPoint point : {QPoint(2,2),QPoint(417,2),QPoint(417,591),QPoint(2,591)}) {
        const auto count=portrait.strokes.size();
        QTest::mousePress(&portrait,Qt::LeftButton,{},point);
        QTest::mouseRelease(&portrait,Qt::LeftButton,{},point);
        if (portrait.strokes.size()!=count+1) return 15;
    }
    paper.setStrokes({stroke});
    paper.selection={1};
    const auto bounds=paper.selectionBounds();
    const auto centerline=QRectF(QPointF(area.left()+.2*area.width(),area.top()+.5*area.height()),
                                 QPointF(area.left()+.6*area.width(),area.top()+.5*area.height())).normalized();
    if(bounds.width()<centerline.width()+30 || paper.strokeImage({1}).width()<centerline.width()+30) return 5;
    paper.show(); app.processEvents(); paper.tool=Tool::Eraser;
    const QPoint eraseAt(qRound(area.left()+.4*area.width()),qRound(area.top()+.5*area.height()));
    QTest::mousePress(&paper,Qt::LeftButton,{},eraseAt);
    QTest::mouseRelease(&paper,Qt::LeftButton,{},eraseAt);
    if(!paper.strokes.isEmpty()) return 6;
    paper.undo(); if(paper.strokes.size()!=1) return 7;
    paper.redo(); if(!paper.strokes.isEmpty()) return 8;
    paper.setStrokes({stroke});

    Notebook notebook=Notebook::create();
    notebook.pages.first().strokes={stroke};
    const auto path=notebookDir.filePath("brushes.inkmate");
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(notebook.toJson()).toJson())<0) return 9;
    file.close();
    if(!file.open(QIODevice::ReadOnly)) return 10;
    const auto reopened=Notebook::fromJson(QJsonDocument::fromJson(file.readAll()).object());
    if(!reopened || reopened->pages.first().strokes.first().brush.width!=32 ||
       reopened->pages.first().strokes.first().brush.color!=QColor("#e05080") ||
       reopened->pages.first().strokes.first().brush.pressureSensitive) return 11;

    auto legacy=notebook.toJson();
    auto page=legacy.value("pages").toArray().first().toObject();
    auto oldStroke=page.value("strokes").toArray().first().toObject(); oldStroke.remove("brush");
    page.insert("strokes",QJsonArray{oldStroke}); legacy.insert("pages",QJsonArray{page});
    const auto oldNotebook=Notebook::fromJson(legacy);
    if(!oldNotebook || oldNotebook->pages.first().strokes.first().brush.width!=12 ||
       oldNotebook->pages.first().strokes.first().brush.color!=QColor("#f6c03e")) return 12;

    qInfo("focused brush controls, uniform alpha rendering, bounds, and portable save/reopen passed");
    return 0;
}
