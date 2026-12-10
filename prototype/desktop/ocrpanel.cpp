#include "ocrpanel.h"

OcrPanel::OcrPanel() {
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(button);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(result);
    result->hide();
    connect(button, &QPushButton::clicked, this, &OcrPanel::recognize);
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish("无法启动 OCR。请用 INKMATE_OCR_PYTHON 指向已安装 RapidOCR 的 Python。");
    });
    connect(&process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
        const auto output = QJsonDocument::fromJson(process.readAllStandardOutput());
        const auto diagnostic = process.readAllStandardError();
        if (code != 0 || exit != QProcess::NormalExit || !output.isArray()) {
            if (runningVersion == selectionVersion) qWarning().noquote() << diagnostic.right(2000);
            finish("OCR 运行失败。请检查 Python 环境中的 rapidocr、onnxruntime 和模型文件。");
            return;
        }
        QStringList lines;
        for (const auto &line : output.array())
            lines.append(line.toObject().value("text").toString());
        finish(lines.isEmpty() ? QString("没有识别到文字") : lines.join('\n'));
    });
}

void OcrPanel::setImage(const QImage &selection) {
    ++selectionVersion;
    image = selection;
    result->hide();
    if (process.state() != QProcess::NotRunning) process.kill();
    button->setEnabled(!image.isNull() && process.state() == QProcess::NotRunning);
}

void OcrPanel::finish(const QString &message) {
    button->setEnabled(!image.isNull());
    if (runningVersion != selectionVersion) return;
    result->setText(message);
    result->show();
}

void OcrPanel::recognize() {
    if (image.isNull() || process.state() != QProcess::NotRunning) return;
    QFile script(":/inkmate/ocr.py");
    QByteArray png;
    QBuffer buffer(&png);
    if (!script.open(QIODevice::ReadOnly) || !buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        result->setText("无法读取选区图像或 OCR 脚本。");
        result->show();
        return;
    }
    button->setEnabled(false);
    result->setText("正在本机识别…");
    result->show();
    runningVersion = selectionVersion;
    const auto python = qEnvironmentVariable("INKMATE_OCR_PYTHON", QString::fromUtf8(OCR_PYTHON));
    process.start(python, {"-c", QString::fromUtf8(script.readAll())});
    process.write(png);
    process.closeWriteChannel();
}
