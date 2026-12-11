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

        if (auto *addPage=action(desk,"添加下一页")) addPage->trigger();
        app.processEvents();
        Paper *secondPage=nullptr;
        for(auto *widget:desk.findChildren<QWidget*>())
            if(auto *canvas=dynamic_cast<Paper*>(widget); canvas && canvas!=paper(desk)) secondPage=canvas;
        verify(secondPage,"notebook UI creates a second page for shortcut routing");
        QFocusEvent focus(QEvent::FocusIn); QApplication::sendEvent(secondPage,&focus);
        if(auto *marker=action(desk,"荧光笔")) marker->trigger();
        QTest::keyClick(desk.windowHandle(),Qt::Key_F6);
        app.processEvents();
        verify(secondPage->tool==Tool::Pen && paper(desk)->tool==Tool::Pen,
               "rebound shortcut updates the active page tool across the notebook");
    }

    {
        Desk reopened;
        reopened.show();
        app.processEvents();
        auto *penAction = action(reopened, "钢笔");
        verify(penAction && penAction->shortcut().toString(QKeySequence::NativeText) ==
                   QKeySequence("F6").toString(QKeySequence::NativeText),
               "shortcut persists across a fresh application window");
        reopened.close();
    }
    return 0;
}
