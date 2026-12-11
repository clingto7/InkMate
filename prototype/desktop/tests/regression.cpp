#define main prototype_entry
#include "../main.cpp"
#undef main

#include <QtTest>
#include <stdexcept>

static void verify(bool test, const char *message) {
    if (!test) throw std::runtime_error(message);
    qInfo().noquote() << message;
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    Desk desk;
    desk.show();
    app.processEvents();

    Paper *paper = nullptr;
    for (auto *widget : desk.findChildren<QWidget *>()) {
        if ((paper = dynamic_cast<Paper *>(widget))) break;
    }
    verify(paper != nullptr, "desktop window exposes a writing canvas");

    auto button = [&](const QString &label) {
        for (auto *candidate : desk.findChildren<QPushButton *>())
            if (candidate->text() == label) return candidate;
        throw std::runtime_error("expected button is missing");
    };
    auto chooseTool = [&](const QString &label) {
        for (auto *action : desk.findChildren<QAction *>()) {
            if (action->text() == label) {
                action->trigger();
                app.processEvents();
                return;
            }
        }
        throw std::runtime_error("expected tool action is missing");
    };
    auto triggerAction = [&](const QString &label) {
        for (auto *action : desk.findChildren<QAction *>()) {
            if (action->text() == label) {
                action->trigger();
                app.processEvents();
                return;
            }
        }
        throw std::runtime_error("expected action is missing");
    };
    auto gesture = [&](std::initializer_list<QPointF> points) {
        QPoint end;
        bool first = true;
        for (const auto point : points) {
            const auto area = paper->inkArea();
            end = QPoint(qRound(area.x() + point.x() * area.width()),
                         qRound(area.y() + point.y() * area.height()));
            if (first) QTest::mousePress(paper, Qt::LeftButton, {}, end);
            else QTest::mouseMove(paper, end);
            first = false;
        }
        QTest::mouseRelease(paper, Qt::LeftButton, {}, end);
        app.processEvents();
    };

    QMenu *palette = nullptr;
    for (auto *menu : desk.findChildren<QMenu *>())
        if (!menu->actions().isEmpty() && menu->actions().first()->text() == "钢笔") palette = menu;
    verify(palette != nullptr, "one reusable tool palette exists");
    int opens = 0;
    QObject::connect(palette, &QMenu::aboutToShow, [&] { ++opens; });
    const QPoint pos = paper->inkArea().center().toPoint();
    const QPoint global = paper->mapToGlobal(pos);
    QPointingDevice pen("test stylus", 53, QInputDevice::DeviceType::Stylus,
                        QPointingDevice::PointerType::Pen,
                        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure,
                        1, 3);
    auto side = [&](QEvent::Type type) {
        QTabletEvent event(type, &pen, pos, global, 0, 0, 0, 0, 0, 0, {}, Qt::RightButton,
                           type == QEvent::TabletPress ? Qt::RightButton : Qt::NoButton);
        QApplication::sendEvent(paper, &event);
    };
    auto contextMenu = [&](QContextMenuEvent::Reason reason) {
        QContextMenuEvent event(reason, pos, global);
        QApplication::sendEvent(paper, &event);
    };
    side(QEvent::TabletPress);
    contextMenu(QContextMenuEvent::Mouse);
    side(QEvent::TabletPress);
    verify(opens == 0, "barrel press and companion context event wait for release");
    side(QEvent::TabletRelease);
    side(QEvent::TabletRelease);
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 1, "one barrel action opens one palette");
    palette->hide();
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 1, "late synthesized event cannot reopen a dismissed palette");
    side(QEvent::TabletPress);
    side(QEvent::TabletRelease);
    verify(opens == 2, "second intentional barrel click opens immediately");
    palette->hide();
    contextMenu(QContextMenuEvent::Keyboard);
    verify(opens == 3, "keyboard menu remains available");
    palette->hide();
    QTest::qWait(QApplication::doubleClickInterval() + 20);
    contextMenu(QContextMenuEvent::Mouse);
    verify(opens == 4 && paper->strokes.size() == 6, "ordinary mouse menu works without stray strokes");
    palette->hide();

    QLocalSocket subscription;
    subscription.connectToServer("inkmate-context-" + QString::number(QCoreApplication::applicationPid()));
    verify(subscription.waitForConnected(1500), "local context subscription connects");
    QJsonObject latest;
    auto read = [&] {
        QTest::qWait(15);
        while (subscription.canReadLine())
            latest = QJsonDocument::fromJson(subscription.readLine()).object();
        return latest;
    };
    auto settle = [&](int count) {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 30000) {
            read();
            if (latest.value("strokes").toArray().size() == count &&
                latest.value("ocr").toObject().value("status") == "current") return;
        }
        throw std::runtime_error("local OCR subscription did not converge");
    };
    settle(6);
    auto lines = [&] { return latest.value("ocr").toObject().value("lines").toArray(); };
    verify(lines().size() == 1 && !lines()[0].toObject().value("text").toString().isEmpty(),
           "real local OCR transcribes the example at startup");
    qInfo().noquote() << "seed recognition:" << lines()[0].toObject().value("text").toString();

    const auto area = paper->inkArea();
    const QPoint press(area.left() + .3 * area.width(), area.top() + .72 * area.height());
    QTest::mousePress(paper, Qt::LeftButton, {}, press);
    bool recognizedMidStroke = false;
    QElapsedTimer midStrokeTimer;
    midStrokeTimer.start();
    int step = 0;
    while (midStrokeTimer.elapsed() < 15000 && !recognizedMidStroke) {
        ++step;
        const int phase = step % 120;
        const int offset = phase <= 60 ? phase : 120 - phase;
        QTest::mouseMove(paper, press + QPoint(offset, 0));
        read();
        if (latest.value("activeStrokeId").toInt() > 0 && lines().size() == 2)
            recognizedMidStroke = true;
    }
    verify(latest.value("strokes").toArray().size() == 7 && latest.value("activeStrokeId").toInt() == 7,
           "subscription exposes the unfinished stroke");
    verify(recognizedMidStroke, "OCR updates while the pointer is still moving");
    const int finalPhase = step % 120;
    const int finalOffset = finalPhase <= 60 ? finalPhase : 120 - finalPhase;
    QTest::mouseRelease(paper, Qt::LeftButton, {}, press + QPoint(finalOffset, 0));
    settle(7);
    verify(lines().size() == 2, "multiple transcribed lines remain in context");

    triggerAction("撤销");
    settle(6);
    verify(lines().size() == 1, "undo invalidates the removed transcription");
    triggerAction("重做");
    settle(7);
    verify(lines().size() == 2, "redo restores the transcription");
    triggerAction("撤销");
    settle(6);

    chooseTool("钢笔");
    gesture({{.1, .5}, {.22, .55}, {.25, .5}});
    verify(paper->strokes.size() == 7, "pen input creates visible ink");
    chooseTool("荧光笔");
    gesture({{.4, .4}, {.6, .4}});
    verify(paper->strokes.size() == 8 && paper->strokes.last().tool == Tool::Marker,
           "marker input creates a marker stroke");
    chooseTool("整笔擦");
    gesture({{.5, .38}, {.5, .42}});
    verify(paper->strokes.size() == 7, "stroke eraser removes ink");
    triggerAction("撤销");
    verify(paper->strokes.size() == 8, "undo restores erased ink");
    triggerAction("重做");
    verify(paper->strokes.size() == 7, "redo reapplies erasure");
    settle(7);

    const auto revisionBeforeLasso = latest.value("revision");
    chooseTool("圈选");
    gesture({{.06, .15}, {.35, .15}, {.35, .32}, {.06, .32}, {.06, .15}});
    verify(paper->selection.size() == 6 && paper->readStrokes(paper->selection).size() == 6,
           "lasso selects the existing example strokes");
    QPushButton *ask = button("问墨伴");
    verify(ask->isVisible() && !paper->strokeImage(paper->selection).isNull(),
           "lasso displays a margin note with its selected ink");
    auto *discussion = desk.findChild<QWidget *>("thread");
    verify(discussion && !discussion->isVisible(), "discussion waits for an explicit request");
    QTest::mouseClick(ask, Qt::LeftButton);
    app.processEvents();
    verify(discussion->isVisible(), "asking opens the anchored discussion");
    read();
    verify(latest.value("revision") == revisionBeforeLasso,
           "lasso and discussion do not change the OCR revision");

    chooseTool("整笔擦");
    gesture({{.02, .52}, {.4, .52}});
    settle(6);
    verify(lines().size() == 1, "erased line disappears from local agent context");
    qInfo() << "final revision" << latest.value("revision")
            << "recognized" << latest.value("ocr").toObject().value("revision");
    return 0;
}
