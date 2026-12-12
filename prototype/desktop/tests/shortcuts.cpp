#define main prototype_entry
#include "../main.cpp"
#undef main

#include <QtTest>
#include <QTemporaryDir>
#include <stdexcept>

static void verify(bool test, const char *message) {
    if (!test) throw std::runtime_error(message);
    qInfo().noquote() << message;
}

static QAction *action(Desk &desk, const QString &label) {
    for (auto *candidate : desk.findChildren<QAction *>())
        if (candidate->text() == label) return candidate;
    return nullptr;
}

static Paper *paper(Desk &desk) {
    for (auto *widget : desk.findChildren<QWidget *>())
        if (auto *canvas = dynamic_cast<Paper *>(widget)) return canvas;
    return nullptr;
}

int main(int argc, char **argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QTemporaryDir settingsDir;
    QTemporaryDir recoveryDir;
    qputenv("INKMATE_RECOVERY_DIR", recoveryDir.path().toLocal8Bit());
    app.setOrganizationName("InkMate");
    app.setApplicationName("墨伴");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());

    {
        Desk desk;
        desk.show();
        app.processEvents();
        auto *settingsAction = desk.findChild<QAction *>("shortcutSettings");
        verify(settingsAction, "shortcut settings are reachable from the Tools menu");
        bool edited = false;
        QTimer::singleShot(0, &desk, [&] {
            auto *dialog = desk.findChild<QDialog *>("shortcutDialog");
            verify(dialog, "shortcut settings open an editable dialog");
            auto *penEditor = dialog->findChild<QKeySequenceEdit *>("shortcut_pen");
            auto *save = dialog->findChild<QPushButton *>("shortcutSave");
            verify(penEditor && save, "pen shortcut can be changed and saved");
            penEditor->setKeySequence(QKeySequence("F6"));
            edited = true;
            QTest::mouseClick(save, Qt::LeftButton);
        });
        settingsAction->trigger();
        app.processEvents();
        verify(edited, "shortcut dialog accepted the new binding");

        auto *penAction = action(desk, "钢笔");
        verify(penAction && penAction->shortcut().toString(QKeySequence::NativeText) ==
                   QKeySequence("F6").toString(QKeySequence::NativeText),
               "saved shortcut is set on the shared pen action");
        verify(penAction->toolTip().contains(QKeySequence("F6").toString(QKeySequence::NativeText)),
               "toolbar tooltip displays the current shortcut");
        verify(penAction->text() == "钢笔", "shortcut editing keeps the QAction label unchanged");

        bool menuHasSameAction = false;
        for (auto *menu : desk.findChildren<QMenu *>())
            menuHasSameAction = menuHasSameAction || menu->actions().contains(penAction);
        verify(menuHasSameAction, "Tools menu contains the shared pen action");

        int activations = 0;
        QObject::connect(penAction, &QAction::triggered, [&activations] { ++activations; });
        for (auto *candidate : desk.findChildren<QAction *>())
            if (candidate->text() == "荧光笔") candidate->trigger();
        desk.windowHandle()->requestActivate();
        verify(QTest::qWaitForWindowActive(&desk), "shortcut window becomes active after dialog closes");
        QTest::keyClick(desk.windowHandle(), Qt::Key_F6);
        app.processEvents();
        verify(activations == 1, "active-window key event activates the shared QAction once");
        verify(paper(desk)->tool == Tool::Pen && penAction->isChecked(), "key event selects and marks the pen tool");
        verify(desk.findChild<QLabel*>("toolStatus")->text().contains("当前工具：钢笔"),
               "keyboard tool selection updates the visible current-tool summary");

        auto *toolbar = desk.findChild<QToolBar *>();
        QToolButton *penButton = nullptr;
        if (toolbar)
            for (auto *button : toolbar->findChildren<QToolButton *>())
                if (button->defaultAction() == penAction) penButton = button;
        verify(penButton, "toolbar exposes the same pen QAction");
        for (auto *candidate : desk.findChildren<QAction *>())
            if (candidate->text() == "荧光笔") candidate->trigger();
        QTest::mouseClick(penButton, Qt::LeftButton);
        app.processEvents();
        verify(paper(desk)->tool == Tool::Pen && penAction->isChecked() && activations == 2,
               "toolbar click selects and marks pen through the same QAction once");

        action(desk,"添加下一页")->trigger();
        app.processEvents();
        Paper *secondPage=nullptr;
        for(auto *widget:desk.findChildren<QWidget*>())
            if(auto *canvas=dynamic_cast<Paper*>(widget); canvas && canvas!=paper(desk)) secondPage=canvas;
        verify(secondPage,"notebook UI creates a second page for shortcut routing");
        secondPage->setFocus(Qt::OtherFocusReason);
        if(auto *marker=action(desk,"荧光笔")) marker->trigger();
        desk.windowHandle()->requestActivate();
        verify(QTest::qWaitForWindowActive(&desk), "notebook receives keyboard input on the new page");
        QTest::keyClick(desk.windowHandle(),Qt::Key_F6);
        app.processEvents();
        verify(secondPage->tool==Tool::Pen && paper(desk)->tool==Tool::Pen,
               "rebound shortcut updates the active page tool across the notebook");

        auto *menu=desk.findChild<QMenu *>("notebookMenu");
        QTest::keyClick(desk.windowHandle(),Qt::Key_F4);
        verify(menu && menu->isVisible(),"F4 opens the notebook menu");
        QTest::keyClick(menu,Qt::Key_Escape);
        verify(!menu->isVisible(),"Escape dismisses the notebook menu");
        verify(menu->actions().contains(settingsAction) && menu->actions().contains(action(desk,"默认文件夹…")),
               "the pen menu exposes both settings from the Tools menu");
        QPointingDevice pen("test pen",45,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                            QInputDevice::Capability::Position,1,2);
        auto selectWithPen = [&](const QString &label) {
            action(desk,"打开笔记菜单")->trigger();
            const auto tip=menu->actionGeometry(action(desk,label)).center();
            for (auto type : {QEvent::TabletPress,QEvent::TabletRelease}) {
                QTabletEvent tap(type,&pen,tip,menu->mapToGlobal(tip),.4,0,0,0,0,0,{},Qt::LeftButton,
                                 type==QEvent::TabletPress ? Qt::LeftButton : Qt::NoButton);
                QApplication::sendEvent(menu,&tap);
            }
            app.processEvents();
        };
        selectWithPen("添加下一页");
        verify(!menu->isVisible(),"a pen tip selects the notebook action and dismisses the menu");
        verify(desk.findChild<QLabel *>("status")->text().contains("第 3 页 / 3 页"),
               "selecting append with the pen adds the third page");
        auto *previous = action(desk,"上一页");
        auto *next = action(desk,"下一页");
        auto *status = desk.findChild<QLabel *>("status");
        verify(previous->isEnabled() && !next->isEnabled(),"last page disables forward navigation");
        selectWithPen("上一页");
        verify(status->text().contains("第 2 页 / 3 页"),"pen menu goes back without appending a page");
        selectWithPen("上一页");
        verify(!previous->isEnabled() && next->isEnabled(),"first page disables backward navigation");
        QToolButton *forward = nullptr;
        for (auto *button : desk.findChildren<QToolButton *>())
            if (button->defaultAction()==next) forward = button;
        verify(forward && forward->isVisible(),"next page is also available beside the page status");
        QTest::mouseClick(forward,Qt::LeftButton);
        app.processEvents();
        verify(status->text().contains("第 2 页 / 3 页"),"visible page button advances exactly once");
        selectWithPen("拖动纸面");
        auto *bar = desk.findChild<QScrollArea *>("pagesScrollArea")->verticalScrollBar();
        const int before = bar->value();
        const QPoint origin = secondPage->mapToGlobal(secondPage->rect().center());
        auto dragEvent = [&](QEvent::Type type, int dy) {
            const QPoint screen = origin + QPoint(0,dy);
            QTabletEvent event(type,&pen,secondPage->mapFromGlobal(screen),screen,.4,0,0,0,0,0,{},
                               type==QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton,
                               type==QEvent::TabletRelease ? Qt::NoButton : Qt::LeftButton);
            QApplication::sendEvent(secondPage,&event);
        };
        dragEvent(QEvent::TabletPress,0);
        dragEvent(QEvent::TabletMove,-40);
        dragEvent(QEvent::TabletMove,-80);
        dragEvent(QEvent::TabletRelease,-80);
        verify(bar->value()==before+80 && secondPage->strokes.isEmpty(),
               "two pen movements scroll by their screen distance without writing");
        penAction->trigger();
        dragEvent(QEvent::TabletPress,0);
        dragEvent(QEvent::TabletMove,-10);
        dragEvent(QEvent::TabletRelease,-10);
        verify(secondPage->strokes.size()==1,"selecting a pen restores writing on the first stroke");
    }

    {
        Desk reopened;
        reopened.show();
        app.processEvents();
        auto *penAction = action(reopened, "钢笔");
        verify(penAction && penAction->shortcut().toString(QKeySequence::NativeText) ==
                   QKeySequence("F6").toString(QKeySequence::NativeText),
               "shortcut persists across a fresh application window");
        QTimer::singleShot(0,[&]{
            auto *chooser=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            verify(chooser,"default folder opens a directory picker");
            chooser->setDirectory(settingsDir.path());
            static_cast<QDialog *>(chooser)->accept();
        });
        action(reopened,"默认文件夹…")->trigger();
        verify(QFileInfo(QSettings().value("files/defaultDirectory").toString()).canonicalFilePath()==
               QFileInfo(settingsDir.path()).canonicalFilePath(),"folder preference was saved");
        Desk nextLaunch;
        nextLaunch.show();
        for (const QString &label: {QString("保存笔记…"),QString("打开笔记…"),QString("导入 PDF 讲义…"),QString("导出批注 PDF…")}) {
            QTimer::singleShot(0,[&]{
                auto *chooser=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                verify(chooser && chooser->directory().canonicalPath()==QDir(settingsDir.path()).canonicalPath(),
                       "document picker uses the chosen folder after restart");
                chooser->reject();
            });
            action(nextLaunch,label)->trigger();
        }
        nextLaunch.close();
        reopened.close();
    }
    return 0;
}
