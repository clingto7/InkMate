#pragma once
#include "paper.h"

class PaperDialog : public QDialog {
public:
    explicit PaperDialog(const NotebookPage &page, QWidget *parent = nullptr);
    NotebookPage configuredPage() const;
private:
    QSizeF sourceSize;
    QComboBox *preset;
    QComboBox *orientation;
    QDoubleSpinBox *width, *height, *grid, *spacing, *lineWidth, *lineLength;
    QComboBox *style;
    QCheckBox *fullWidth;
};
