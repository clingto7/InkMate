#pragma once
#include <QtWidgets>

class OcrPanel : public QWidget {
public:
    OcrPanel();
    void setImage(const QImage &selection);
private:
    QImage image;
    QProcess process;
    QPushButton *button = new QPushButton("识别这一行");
    QLabel *result = new QLabel;
    quint64 selectionVersion = 0;
    quint64 runningVersion = 0;
    void recognize();
    void finish(const QString &message);
};
