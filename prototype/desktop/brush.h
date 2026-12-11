#pragma once

#include <QtWidgets>
#include <functional>

enum class Tool;

struct BrushAppearance {
    QColor color{"#243e3c"};
    qreal width = 2.5;
    bool pressureSensitive = true;
    QJsonObject toJson() const;
    static BrushAppearance fromJson(const QJsonObject &, Tool);
};

class BrushPanel : public QWidget {
public:
    explicit BrushPanel(QWidget *parent = nullptr);
    void setTool(Tool);
    Tool activeTool() const;
    BrushAppearance appearance(Tool) const;
    std::function<void(Tool, BrushAppearance)> appearanceChanged;
private:
    void loadSettings();
    void saveSettings();
    void updateControls();
    void publish();
    Tool currentTool;
    BrushAppearance pen, marker;
    QPushButton *colorButton;
    QDoubleSpinBox *widthControl;
    QCheckBox *pressureControl;
    QComboBox *presetControl;
    QLineEdit *presetName;
};
