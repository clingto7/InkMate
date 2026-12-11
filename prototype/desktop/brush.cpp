#include "brush.h"
#include "paper.h"

QJsonObject BrushAppearance::toJson() const {
    return {{"color", color.name(QColor::HexArgb)}, {"width", width},
            {"pressureSensitive", pressureSensitive}};
}

BrushAppearance BrushAppearance::fromJson(const QJsonObject &object, Tool tool) {
    BrushAppearance result;
    if (tool == Tool::Marker) {
        result.color = QColor("#f6c03e");
        result.width = 12;
        result.pressureSensitive = false;
    }
    const QColor color(object.value("color").toString());
    if (color.isValid()) result.color = color;
    const auto width = object.value("width").toDouble(result.width);
    if (width >= 0.5 && width <= 64) result.width = width;
    result.pressureSensitive = object.value("pressureSensitive").toBool(result.pressureSensitive);
    return result;
}

BrushPanel::BrushPanel(QWidget *parent)
    : QWidget(parent), currentTool(Tool::Pen), colorButton(new QPushButton(this)),
      widthControl(new QDoubleSpinBox(this)), pressureControl(new QCheckBox("压感", this)),
      presetControl(new QComboBox(this)), presetName(new QLineEdit(this)) {
    setObjectName("brushPanel");
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(2, 0, 2, 0);
    auto *title = new QLabel("笔触", this);
    colorButton->setObjectName("brushColor");
    colorButton->setToolTip("选择笔触颜色");
    widthControl->setObjectName("brushWidth");
    widthControl->setRange(.5, 64);
    widthControl->setSingleStep(.5);
    widthControl->setSuffix(" px");
    pressureControl->setObjectName("brushPressure");
    presetControl->setObjectName("brushPresets");
    presetControl->setMinimumWidth(95);
    presetName->setObjectName("brushPresetName");
    presetName->setPlaceholderText("预设名");
    presetName->setMaximumWidth(110);
    auto *save = new QPushButton("保存预设", this);
    save->setObjectName("saveBrushPreset");
    layout->addWidget(title);
    layout->addWidget(colorButton);
    layout->addWidget(widthControl);
    layout->addWidget(pressureControl);
    layout->addWidget(presetControl);
    layout->addWidget(presetName);
    layout->addWidget(save);
    loadSettings();
    connect(colorButton, &QPushButton::clicked, this, [this] {
        auto selected = QColorDialog::getColor(appearance(currentTool).color, this, "笔触颜色",
                                                QColorDialog::ShowAlphaChannel);
        if (selected.isValid()) {
            auto value = appearance(currentTool); value.color = selected;
            (currentTool == Tool::Pen ? pen : marker) = value;
            saveSettings(); updateControls(); publish();
        }
    });
    connect(widthControl, &QDoubleSpinBox::valueChanged, this, [this](double width) {
        auto value = appearance(currentTool); value.width = width;
        (currentTool == Tool::Pen ? pen : marker) = value;
        saveSettings(); publish();
    });
    connect(pressureControl, &QCheckBox::toggled, this, [this](bool enabled) {
        auto value = appearance(currentTool); value.pressureSensitive = enabled;
        (currentTool == Tool::Pen ? pen : marker) = value;
        saveSettings(); publish();
    });
    connect(presetControl, &QComboBox::currentTextChanged, this, [this](const QString &name) {
        if (name.isEmpty()) return;
        QSettings settings; settings.beginGroup("brushPresets");
        const auto preset = BrushAppearance::fromJson(
            QJsonDocument::fromJson(settings.value(name).toByteArray()).object(), currentTool);
        settings.endGroup();
        (currentTool == Tool::Pen ? pen : marker) = preset;
        saveSettings(); updateControls(); publish();
    });
    connect(save, &QPushButton::clicked, this, [this] {
        const auto name = presetName->text().trimmed();
        if (name.isEmpty()) return;
        QSettings settings;
        settings.setValue("brushPresets/" + name,
                          QJsonDocument(appearance(currentTool).toJson()).toJson(QJsonDocument::Compact));
        presetName->clear(); loadSettings();
    });
    updateControls();
}

void BrushPanel::loadSettings() {
    QSettings settings;
    pen = BrushAppearance::fromJson(QJsonDocument::fromJson(settings.value("brush/pen").toByteArray()).object(), Tool::Pen);
    marker = BrushAppearance::fromJson(QJsonDocument::fromJson(settings.value("brush/marker").toByteArray()).object(), Tool::Marker);
    const auto selected = presetControl->currentText();
    presetControl->blockSignals(true);
    presetControl->clear(); presetControl->addItem("");
    settings.beginGroup("brushPresets");
    for (const auto &name : settings.allKeys()) presetControl->addItem(name);
    settings.endGroup();
    const int index = presetControl->findText(selected);
    if (index >= 0) presetControl->setCurrentIndex(index);
    presetControl->blockSignals(false);
}

void BrushPanel::saveSettings() {
    QSettings settings;
    settings.setValue("brush/pen", QJsonDocument(pen.toJson()).toJson(QJsonDocument::Compact));
    settings.setValue("brush/marker", QJsonDocument(marker.toJson()).toJson(QJsonDocument::Compact));
}

void BrushPanel::setTool(Tool tool) {
    if (tool != Tool::Pen && tool != Tool::Marker) return;
    currentTool = tool;
    presetControl->setCurrentIndex(0);
    updateControls();
}

Tool BrushPanel::activeTool() const { return currentTool; }
BrushAppearance BrushPanel::appearance(Tool tool) const { return tool == Tool::Marker ? marker : pen; }

void BrushPanel::updateControls() {
    const auto value = appearance(currentTool);
    colorButton->setText(value.color.name(QColor::HexRgb));
    colorButton->setStyleSheet(QString("background:%1; color:%2")
        .arg(value.color.name(QColor::HexRgb), value.color.lightness() < 130 ? "white" : "black"));
    widthControl->blockSignals(true); widthControl->setValue(value.width); widthControl->blockSignals(false);
    pressureControl->blockSignals(true); pressureControl->setChecked(value.pressureSensitive); pressureControl->blockSignals(false);
}

void BrushPanel::publish() {
    if (appearanceChanged) appearanceChanged(currentTool, appearance(currentTool));
}
