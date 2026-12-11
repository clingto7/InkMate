#include "paper.h"
#include "livecontext.h"
#include "buildmetadata.h"

#include <cstdio>

// Desktop interaction prototype. Which arrangement keeps writing and margin discussion within reach?
class Desk : public QMainWindow {
    Paper *paper = new Paper;
    QFrame *note = new QFrame(paper);
    QLabel *hint = new QLabel;
    QLabel *status = new QLabel;
    QWidget *discussion = new QWidget;
    QLabel *crop = new QLabel;
    LiveContext *context = new LiveContext(paper);
    QTextEdit *history = new QTextEdit;
    QLineEdit *question = new QLineEdit;
    QAction *undoAction;
    QAction *redoAction;
    QMap<QList<int>, QStringList> threads;
    QToolBar *tools = new QToolBar("写画工具",this);
    QList<QAction*> implements;
    QString prompt() const {
        if (paper->selection == QList<int>{1,2,3,4,5,6}) return "如果 x 增加 1，y 会怎样变化？";
        return "试着用一句话说说，圈出的这一处表达了什么？";
    }
    void positionNote() {
        if (!note->isVisible()) return;
        note->adjustSize();
        const int y = qBound(8, qRound(paper->selectionBounds().center().y()-note->height()/2),
                             qMax(8,qRound(paper->inkArea().bottom())-note->height()));
        note->move(qRound(paper->inkArea().right())+15,y);
    }
    void refresh() {
        status->setText(QString("%1     ·     %2 笔     ·     圈中 %3 笔")
            .arg(paper->inputStatus).arg(paper->strokes.size()).arg(paper->selection.size()));
        if (!context->error().isEmpty()) status->setText(status->text()+"     ·     "+context->error());
        undoAction->setEnabled(paper->canUndo()); redoAction->setEnabled(paper->canRedo());
    }
    void updateThread() {
        auto messages = threads.value(paper->selection);
        messages.prepend("墨伴（演示）\n"+prompt());
        history->setPlainText(messages.join("\n\n"));
        history->moveCursor(QTextCursor::End);
    }
    void showThread() {
        if (paper->selection.isEmpty()) return;
        discussion->show();
        updateThread(); question->setFocus();
    }
protected:
    bool eventFilter(QObject *watched,QEvent *event) override {
        if (watched==paper && event->type()==QEvent::Resize) positionNote();
        return QMainWindow::eventFilter(watched,event);
    }
public:
    Desk() {
        setWindowTitle("墨伴 · 桌面原型");
        resize(1020,680);
        setStyleSheet(R"(
            QMainWindow, QWidget#desk { background: #e9ece5; color: #233d36; }
            QToolBar { background: #f4f4ec; border: 0; padding: 6px; spacing: 4px; }
            QToolButton, QPushButton, QComboBox { padding: 5px 10px; border-radius: 5px; color: #233d36; background: #e5e9df; }
            QToolButton:disabled { color: #727d73; background: transparent; }
            QToolButton:checked, QPushButton#ask { background: #275b4d; color: white; }
            QToolButton:hover { background: #d3e2d7; color: #233d36; }
            QFrame#note { background: #e5efe3; border: 1px solid #bdd1be; border-radius: 7px; }
            QFrame#note QLabel, QWidget#thread QLabel, QLabel#docTitle, QLabel#status { color: #294b40; }
            QWidget#thread { background: #f7f8f2; border-radius: 8px; }
            QTextEdit, QLineEdit { background: #fffdf8; color: #263d35; border: 1px solid #ccd5c8; padding: 6px; }
        )");

        tools->setMovable(false); addToolBar(tools);
        auto group = new QActionGroup(this);
        auto addTool = [&](QString label,QString key,Tool mode) {
            QAction *a=tools->addAction(label); a->setCheckable(true); a->setShortcut(QKeySequence(key));
            a->setToolTip(label+" ("+key+")"); group->addAction(a); implements.append(a);
            connect(a,&QAction::triggered,this,[this,mode]{paper->tool=mode;});
        };
        addTool("钢笔","P",Tool::Pen); addTool("荧光笔","H",Tool::Marker);
        addTool("整笔擦","E",Tool::Eraser); addTool("圈选","S",Tool::Lasso);
        implements.first()->setChecked(true); tools->addSeparator();
        undoAction=tools->addAction("撤销"); undoAction->setShortcut(QKeySequence::Undo);
        redoAction=tools->addAction("重做"); redoAction->setShortcut(QKeySequence::Redo);
        connect(undoAction,&QAction::triggered,paper,&Paper::undo);
        connect(redoAction,&QAction::triggered,paper,&Paper::redo);
        auto palette = new QMenu(this);
        palette->addActions(implements);
        paper->paletteRequested=[palette](QPoint at){
            if (!palette->isVisible()) palette->popup(at);
        };

        auto desk=new QWidget; desk->setObjectName("desk"); setCentralWidget(desk);
        auto column=new QVBoxLayout(desk); column->setContentsMargins(22,16,22,10);
        auto head=new QHBoxLayout;
        auto title=new QLabel("墨伴   /   草稿纸"); title->setObjectName("docTitle");
        QFont heading=title->font(); heading.setPointSize(19); heading.setBold(true); title->setFont(heading);
        head->addWidget(title); head->addStretch();
        auto layoutChoice=new QComboBox;
        layoutChoice->addItems({"工具在上","左手工具栏","底部工具栏"});
        connect(layoutChoice,&QComboBox::currentIndexChanged,this,[this](int i){
            const Qt::ToolBarArea positions[]={Qt::TopToolBarArea,Qt::LeftToolBarArea,Qt::BottomToolBarArea};
            addToolBar(positions[i],tools); refresh();
        });
        head->addWidget(layoutChoice); column->addLayout(head);
        auto body=new QHBoxLayout; body->setSpacing(12); column->addLayout(body,1); body->addWidget(paper,1);
        status->setToolTip("Agent 会话 PID  "+QString::number(QCoreApplication::applicationPid()));
        status->setObjectName("status"); column->addWidget(status);
        auto buildInfo = new QLabel(QString::fromStdString(BuildMetadata::current().displayText()));
        buildInfo->setObjectName("buildInfo");
        buildInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(buildInfo);

        note->setObjectName("note"); note->setFixedWidth(150);
        auto margin=new QVBoxLayout(note);
        margin->addWidget(new QLabel("页边批注 · 演示"));
        hint->setWordWrap(true); margin->addWidget(hint);
        auto ask=new QPushButton("问墨伴"); ask->setObjectName("ask"); margin->addWidget(ask);
        connect(ask,&QPushButton::clicked,this,[this]{showThread();}); note->hide();

        discussion->setObjectName("thread"); discussion->setFixedWidth(255); body->addWidget(discussion);
        auto chat=new QVBoxLayout(discussion); auto chatHead=new QHBoxLayout;
        chatHead->addWidget(new QLabel("选区讨论 · 本地演示")); chatHead->addStretch();
        auto close=new QPushButton("收起"); chatHead->addWidget(close); chat->addLayout(chatHead);
        connect(close,&QPushButton::clicked,discussion,&QWidget::hide);
        chat->addWidget(crop); history->setReadOnly(true); chat->addWidget(history,1);
        question->setPlaceholderText("对这处笔迹追问…"); chat->addWidget(question);
        auto send=new QPushButton("发送"); chat->addWidget(send);
        auto submit=[this]{
            QString text=question->text().trimmed();
            if (text.isEmpty() || paper->selection.isEmpty()) return;
            threads[paper->selection].append("我\n"+text);
            threads[paper->selection].append("墨伴（预置回复）\n可以在下一行写出你的想法，再圈出来一起看。");
            question->clear(); updateThread();
        };
        connect(send,&QPushButton::clicked,this,submit); connect(question,&QLineEdit::returnPressed,this,submit);
        discussion->hide();
        paper->changed=[this]{refresh();};
        paper->inkChanged=[this]{context->inkChanged();};
        context->statusChanged=[this]{refresh();};
        paper->selected=[this]{
            discussion->hide(); question->clear();
            const auto image = paper->strokeImage(paper->selection);
            if (!image.isNull())
                crop->setPixmap(QPixmap::fromImage(image).scaled(220,70,Qt::KeepAspectRatio,Qt::SmoothTransformation));
            if (paper->selection.isEmpty()) note->hide();
            else {hint->setText(prompt()); note->show(); positionNote();}
        };
        paper->installEventFilter(this); refresh();
    }
};

int main(int argc,char **argv) {
    if (argc >= 2 && QByteArray(argv[1]) == "--build-info") {
        const auto metadata = BuildMetadata::current();
        std::printf("%s\n", metadata.displayText().c_str());
        return 0;
    }
    if (argc >= 2 && (QByteArray(argv[1])=="--read-context" || QByteArray(argv[1])=="--watch-context")) {
        QCoreApplication cli(argc,argv);
        return readAgentContext(cli.arguments().value(2),cli.arguments().at(1)=="--watch-context");
    }
    QApplication app(argc,argv);
    app.setApplicationName("墨伴");
    Desk desk; desk.show();
    if (argc >= 2 && QByteArray(argv[1]) == "--smoke-ui") {
        app.processEvents();
        return 0;
    }
    return app.exec();
}
