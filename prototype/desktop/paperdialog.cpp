#include "paperdialog.h"
#include <QSignalBlocker>

namespace {
const QList<QPair<QString, QSizeF>> paperPresets = {
    {"A4", {210, 297}}, {"A3", {297, 420}}, {"A5", {148, 210}},
    {"Letter", {215.9, 279.4}}, {"Legal", {215.9, 355.6}}
};

QDoubleSpinBox *millimeterSpinBox(const QString &name, double minimum,
                                  double maximum, double value,
                                  QWidget *parent) {
    auto *spinBox = new QDoubleSpinBox(parent);
    spinBox->setObjectName(name);
    spinBox->setRange(minimum, maximum);
    spinBox->setDecimals(2);
    spinBox->setValue(value);
    spinBox->setSuffix(" mm");
    return spinBox;
}

int matchingPreset(const QSizeF &size) {
    for (qsizetype i = 0; i < paperPresets.size(); ++i) {
        const auto presetSize = paperPresets[i].second;
        if (qFuzzyCompare(size.width(), presetSize.width()) &&
            qFuzzyCompare(size.height(), presetSize.height()))
            return int(i) + 1;
        if (qFuzzyCompare(size.width(), presetSize.height()) &&
            qFuzzyCompare(size.height(), presetSize.width()))
            return int(i) + 1;
    }
    return 0;
}
}

PaperDialog::PaperDialog(const NotebookPage &page, QWidget *parent)
    : QDialog(parent) {
    setObjectName("paperSettingsDialog");
    setWindowTitle("纸张设置");

    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    preset = new QComboBox(this);
    preset->setObjectName("paperPreset");
    preset->addItem("自定义", QSizeF());
    for (const auto &item : paperPresets)
        preset->addItem(item.first, item.second);

    orientation = new QComboBox(this);
    orientation->setObjectName("paperOrientation");
    orientation->addItems({"纵向", "横向"});

    width = millimeterSpinBox("paperWidthMm", 50, 2000,
                              page.millimeters.width(), this);
    height = millimeterSpinBox("paperHeightMm", 50, 2000,
                               page.millimeters.height(), this);

    style = new QComboBox(this);
    style->setObjectName("paperStyle");
    style->addItem("空白", "blank");
    style->addItem("横线", "ruled");
    style->addItem("方格", "grid");

    grid = millimeterSpinBox("gridSideMm", 1, 100, page.gridSpacing, this);
    spacing = millimeterSpinBox("ruledSpacingMm", 2, 100,
                                page.ruledSpacing, this);
    lineWidth = millimeterSpinBox("ruledLineWidthMm", .05, 3,
                                  page.ruledWidth, this);
    lineLength = millimeterSpinBox("ruledLengthMm", 10, 2000,
                                   page.ruledLength == FullPaperWidth ? page.millimeters.width() : page.ruledLength, this);
    fullWidth = new QCheckBox("随纸张铺满", this);
    fullWidth->setObjectName("ruledFullWidth");
    fullWidth->setChecked(page.ruledLength == FullPaperWidth);
    lineLength->setDisabled(fullWidth->isChecked());
    connect(fullWidth, &QCheckBox::toggled, lineLength, &QWidget::setDisabled);

    form->addRow("纸型", preset);
    form->addRow("方向", orientation);
    form->addRow("宽", width);
    form->addRow("高", height);
    form->addRow("纸面", style);
    form->addRow("方格边长", grid);
    form->addRow("横线行距", spacing);
    form->addRow("横线宽度", lineWidth);
    auto *lengthRow = new QHBoxLayout;
    lengthRow->addWidget(fullWidth);
    lengthRow->addWidget(lineLength);
    form->addRow("横线长度", lengthRow);
    if (page.sourcePdfPage >= 0) {
        sourceSize = page.millimeters;
        width->setRange(sourceSize.width(), sourceSize.width());
        height->setRange(sourceSize.height(), sourceSize.height());
        preset->setEnabled(false);
        orientation->setEnabled(false);
        width->setEnabled(false);
        height->setEnabled(false);
        form->addRow(new QLabel("讲义原页保留 PDF 原始尺寸。", this));
    }
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setObjectName("paperSettingsApply");
    layout->addWidget(buttons);

    orientation->setCurrentIndex(page.millimeters.width() >
                                         page.millimeters.height()
                                     ? 1
                                     : 0);
    preset->setCurrentIndex(matchingPreset(page.millimeters));
    style->setCurrentIndex(style->findData(page.paper));

    auto updatePreset = [this] {
        const QSignalBlocker blocker(preset);
        preset->setCurrentIndex(matchingPreset({width->value(), height->value()}));
    };
    connect(width, &QDoubleSpinBox::valueChanged, this,
            [this, updatePreset](double) {
                orientation->setCurrentIndex(width->value() > height->value()
                                                  ? 1
                                                  : 0);
                updatePreset();
            });
    connect(height, &QDoubleSpinBox::valueChanged, this,
            [this, updatePreset](double) {
                orientation->setCurrentIndex(width->value() > height->value()
                                                  ? 1
                                                  : 0);
                updatePreset();
            });
    connect(preset, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto size = preset->itemData(index).toSizeF();
        if (size.isEmpty())
            return;
        const bool landscape = orientation->currentIndex() == 1;
        const QSizeF oriented = landscape ? QSizeF(size.height(), size.width())
                                          : size;
        const QSignalBlocker widthBlocker(width);
        const QSignalBlocker heightBlocker(height);
        width->setValue(oriented.width());
        height->setValue(oriented.height());
    });
    connect(orientation, &QComboBox::currentIndexChanged, this,
            [this, updatePreset](int index) {
                if ((index == 1) != (width->value() > height->value())) {
                    const QSignalBlocker widthBlocker(width);
                    const QSignalBlocker heightBlocker(height);
                    const double oldWidth = width->value();
                    width->setValue(height->value());
                    height->setValue(oldWidth);
                }
                updatePreset();
            });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

NotebookPage PaperDialog::configuredPage() const {
    NotebookPage result;
    result.millimeters = sourceSize.isValid() ? sourceSize : QSizeF(width->value(), height->value());
    result.paper = style->currentData().toString();
    result.gridSpacing = grid->value();
    result.ruledSpacing = spacing->value();
    result.ruledWidth = lineWidth->value();
    result.ruledLength = fullWidth->isChecked() ? FullPaperWidth : lineLength->value();
    return result;
}
