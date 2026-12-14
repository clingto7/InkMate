#include "paper.h"
#include "pdfdocument.h"
#include "pdfexport.h"
#include "livecontext.h"
#include "recovery.h"
#include "paperdialog.h"
#include "providerdialog.h"
#include "localbackend.h"
#include "tutor.h"
#include <QFileDialog>
#include <QCryptographicHash>
#include <QScrollArea>
#include <QUuid>
#include <QStandardPaths>
#include <QScopedValueRollback>
#include <QSettings>
#include "buildmetadata.h"
#include "viewtransform.h"
#include "privatepython.h"
#include "classroomverification.h"

#include <cstdio>
#include <algorithm>
#include <cmath>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QFileDialog>
#include <QMessageBox>
#ifdef INKMATE_HAS_ICON
#include <QIcon>
#endif
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <memory>
#include <limits>

static QString shortcutSettingKey(const QAction *action) {
    return "shortcuts/" + action->objectName();
}

static QList<QPolygonF> offlineEquationSample() {
    return {{{.13,.22},{.145,.25},{.16,.22}},{{.16,.22},{.14,.28},{.13,.285}},
        {{.19,.233},{.225,.233}},{{.19,.249},{.225,.249}},{{.253,.222},{.283,.258}},{{.282,.222},{.251,.26}}};
}

static void updateShortcutPresentation(QAction *action) {
    const QString sequence = action->shortcut().toString(QKeySequence::NativeText);
    const QString label = action->text();
    action->setToolTip(sequence.isEmpty() ? label : label + " (" + sequence + ")");
}

// Desktop interaction prototype. Which arrangement keeps writing and margin discussion within reach?
class Desk : public QMainWindow {
    Paper *paper = new Paper;
    Paper *activePaper = paper;
    QFrame *note = new QFrame(paper);
    QLabel *hint = new QLabel;
    QLabel *transcript = new QLabel;
    QWidget *card = new QWidget;
    QPushButton *marker = new QPushButton;
    QWidget *sources = new QWidget;
    QList<QPushButton*> links;
    QPushButton *pairButton = new QPushButton("跨端接力");
    QPushButton *syncButton = new QPushButton("刷新同步");
    QLabel *code = new QLabel;
    QString expandedCheck;
    QString foldedQuestion;
    QLabel *status = new QLabel;
    QWidget *discussion = new QWidget;
    QLabel *crop = new QLabel;
    LiveContext *context = new LiveContext(paper);
    QTextEdit *history = new QTextEdit;
    QLineEdit *question = new QLineEdit;
    QAction *undoAction;
    QAction *redoAction;
    QToolBar *tools = new QToolBar("写画工具",this);
    BrushPanel *brushes = nullptr;
    QLabel *toolStatus = nullptr;
    QAction *brushPanelAction = nullptr;
    QList<QAction*> implements;
    Notebook notebook = Notebook::create();
    TutorScheduler tutor;
    TrialLog trial;
    QHash<QString, QString> visibleAnchors;
    QLabel *delivery = new QLabel;
    QLabel *recording = new QLabel("● 试写记录中");
    QPushButton *exportTrialBtn = new QPushButton("导出试写记录…");
    QPushButton *retry = new QPushButton;
    QPushButton *correct = new QPushButton("纠正误读");
    QPushButton *understood = new QPushButton("✓ 已理解");
    QPushButton *send = new QPushButton("发送");
    QTimer deliveryTimer;
    QScrollArea *pagesView = new QScrollArea;
    QWidget *pagesContainer = new QWidget;
    QVBoxLayout *pagesLayout = nullptr;
    ViewTransform viewTransform;
    QAction *dragPaper = nullptr;
    QAction *previousPage;
    QAction *nextPage;
    bool spaceDown = false;
    bool panning = false;
    QPoint panPosition;
    bool marginDrag = false;
    bool marginTablet = false;
    QPointF previousMarginPoint;
    QPointer<Paper> enteredPage;
    qreal fitScale = 1.0;
    QString currentFile;
    bool loadingDocument = false;
    bool adjustingView = false;
    QMenu *documentMenu = nullptr;
    bool dirty = false;
    RecoveryStore recovery{RecoveryStore::defaultRootDirectory()};
    std::unique_ptr<PdfRenderSession> pdfSession;
    QString recoveryFile;
    QString sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    std::unique_ptr<QLockFile> recoveryLock;
    QTimer recoveryTimer;
    QString pageId = notebook.pages.first().id;
    QString freshId() const { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
    void capturePage() {
        if (loadingDocument) return;
        for (auto *widget : pagesContainer->findChildren<QWidget*>()) if(auto *canvas=dynamic_cast<Paper*>(widget))
            for (auto &page : notebook.pages) if(canvas->property("pageId").toString()==page.id) {
                page.strokes=canvas->strokes; page.millimeters=canvas->pageMillimeters;
                page.paper=canvas->paperStyle; page.gridSpacing=canvas->gridSpacing;
                page.ruledSpacing=canvas->ruledSpacing; page.ruledWidth=canvas->ruledWidth; page.ruledLength=canvas->ruledLength;
            }
    }
    QSizeF pageBaseSize(const Paper *canvas) const {
        const qreal factor = 760.0 / canvas->pageMillimeters.height();
        return {canvas->pageMillimeters.width() * factor, 760.0};
    }
    void updatePageGeometry() {
        if(!pagesView || !pagesContainer || !paper) return;
        const QScopedValueRollback<bool> adjusting(adjustingView, true);
        const QSize viewport=pagesView->viewport()->size();
        if(pagesContainer->findChildren<QWidget*>().isEmpty()) return;
        const qreal scale=viewTransform.zoom();
        qreal widest=0;
        for(auto *widget:pagesContainer->findChildren<QWidget*>()) if(auto *canvas=dynamic_cast<Paper*>(widget)) {
            const QSizeF base=pageBaseSize(canvas);
            QSize size(qRound(base.width()*scale*fitScale),qRound(base.height()*scale*fitScale));
            canvas->setContentsMargins(0,0,0,0);
            canvas->setDisplaySize(size);
            widest=qMax(widest,qreal(size.width()));
        }
        for(auto *widget:pagesContainer->findChildren<QWidget*>()) if(auto *canvas=dynamic_cast<Paper*>(widget)) {
            pagesLayout->setAlignment(canvas,Qt::AlignHCenter|Qt::AlignTop);
        }
        const QSize content=pagesLayout->sizeHint();
        const QSize extent(qMax(viewport.width(),qMax(content.width(),qRound(widest+32))),
                           qMax(viewport.height(),content.height()));
        pagesContainer->setMinimumSize(extent);
        pagesContainer->resize(extent);
        pagesContainer->updateGeometry();
        pagesLayout->activate();
    }
    void fitPages() {
        Paper *target=activePaper ? activePaper : paper;
        const QSize viewport=pagesView->viewport()->size();
        const QSizeF size=pageBaseSize(target);
        fitScale=qBound(.25,qMin(viewport.width()-32>0?(viewport.width()-32)/size.width():.25,
                                 viewport.height()-24>0?(viewport.height()-24)/size.height():.25),1.0);
        viewTransform.set(1.0);
        updatePageGeometry();
        scrollPageIntoView(target);
    }
    void zoomPages(qreal factor, QPoint anchor, Paper *anchorCanvas, QPointF globalAnchor, QPointF normalized) {
        const QScopedValueRollback<bool> adjusting(adjustingView, true);
        viewTransform.zoomBy(factor);
        updatePageGeometry();
        QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
        if(anchorCanvas) {
            const QRectF ink=anchorCanvas->inkArea();
            const QPoint local(qRound(ink.left()+normalized.x()*ink.width()),qRound(ink.top()+normalized.y()*ink.height()));
            const QPoint global=anchorCanvas->mapToGlobal(local);
            const QPoint drift=global-globalAnchor.toPoint();
            pagesView->horizontalScrollBar()->setValue(pagesView->horizontalScrollBar()->value()+drift.x());
            pagesView->verticalScrollBar()->setValue(pagesView->verticalScrollBar()->value()+drift.y());
        }
    }
    bool handleMarginInk(QObject *target, QEvent *event) {
        auto *source = qobject_cast<QWidget *>(target);
        auto *sourcePage = dynamic_cast<Paper *>(target);
        if (!sourcePage && target != pagesContainer && target != pagesView->viewport()) return false;
        const auto type = event->type();
        const bool tablet = type == QEvent::TabletPress || type == QEvent::TabletMove || type == QEvent::TabletRelease;
        if (!tablet && type != QEvent::MouseButtonPress && type != QEvent::MouseMove && type != QEvent::MouseButtonRelease) return false;
        const auto *pointer = static_cast<QSinglePointEvent *>(event);
        const auto *pen = tablet ? static_cast<QTabletEvent *>(event) : nullptr;
        const bool press = type == QEvent::TabletPress || type == QEvent::MouseButtonPress;
        const bool release = type == QEvent::TabletRelease || type == QEvent::MouseButtonRelease;
        if ((press || release) && pointer->button() != Qt::LeftButton) return false;
        const QPointF global = source->mapToGlobal(pointer->position());
        if (press) {
            if (spaceDown || dragPaper->isChecked() || (sourcePage && sourcePage->inkArea().contains(pointer->position())) ||
                (activePaper->tool != Tool::Pen && activePaper->tool != Tool::Marker) ||
                (pen && pen->pointerType() == QPointingDevice::PointerType::Eraser)) return false;
            marginDrag = true;
            marginTablet = tablet;
            previousMarginPoint = global;
            enteredPage.clear();
        } else if (!marginDrag || tablet != marginTablet) {
            return false;
        } else {
            Sample sample{{},pointer->timestamp(),pen ? std::optional<qreal>(pen->pressure()) : std::nullopt,
                          pen ? QPointF(pen->xTilt(),pen->yTilt()) : QPointF(),pointer->buttons()};
            if (!enteredPage && pagesView->viewport()->rect().contains(pagesView->viewport()->mapFromGlobal(global).toPoint())) {
                for (int i=0; i<pagesLayout->count(); ++i) {
                    auto *page = dynamic_cast<Paper *>(pagesLayout->itemAt(i)->widget());
                    if (!page) continue;
                    const QRectF area = page->inkArea();
                    const QPointF local = page->mapFromGlobal(global);
                    if (!area.contains(local)) continue;
                    const QPointF previous = page->mapFromGlobal(previousMarginPoint);
                    const QPointF delta = local - previous;
                    qreal t = 0;
                    if (previous.x()<area.left()) t=qMax(t,(area.left()-previous.x())/delta.x());
                    if (previous.x()>area.right()) t=qMax(t,(area.right()-previous.x())/delta.x());
                    if (previous.y()<area.top()) t=qMax(t,(area.top()-previous.y())/delta.y());
                    if (previous.y()>area.bottom()) t=qMax(t,(area.bottom()-previous.y())/delta.y());
                    const QPointF entry = previous + delta*t;
                    activatePage(page->property("pageId").toString(), false);
                    enteredPage = page;
                    page->apply(QEvent::TabletPress,QPointF(qBound(area.left(),entry.x(),area.right()),qBound(area.top(),entry.y(),area.bottom())),sample,false);
                    break;
                }
            }
            if (enteredPage)
                enteredPage->apply(release ? QEvent::TabletRelease : QEvent::TabletMove,
                                   enteredPage->mapFromGlobal(global),sample,false);
            previousMarginPoint = global;
            if (release) { marginDrag=false; enteredPage.clear(); }
        }
        event->accept();
        return true;
    }
    bool handleViewEvent(QObject *target,QEvent *event) {
        auto *canvas=dynamic_cast<Paper*>(target);
        const bool pageTarget=canvas!=nullptr;
        if(!pageTarget && target!=pagesView->viewport() && target!=pagesView && target!=pagesContainer) return false;
        if(event->type()==QEvent::KeyPress) {
            auto *key=static_cast<QKeyEvent*>(event);
            if(key->key()==Qt::Key_Space && !key->isAutoRepeat()) { spaceDown=true; return true; }
            if((key->modifiers()&Qt::ControlModifier) && (key->key()==Qt::Key_0 || key->key()==Qt::Key_F)) { fitPages(); return true; }
        }
        if(event->type()==QEvent::KeyRelease) {
            auto *key=static_cast<QKeyEvent*>(event);
            if(key->key()==Qt::Key_Space) { spaceDown=false; panning=false; pagesView->viewport()->unsetCursor(); return true; }
        }
        if(event->type()==QEvent::MouseMove && spaceDown && !panning) {
            pagesView->viewport()->setCursor(Qt::OpenHandCursor);
        }
        if(event->type()==QEvent::Wheel) {
            auto *wheel=static_cast<QWheelEvent*>(event);
            if(wheel->modifiers()&Qt::ControlModifier) {
                const int delta=wheel->angleDelta().y();
                QPoint anchor=wheel->position().toPoint();
                if(target==pagesView) anchor=pagesView->viewport()->mapFrom(pagesView,anchor);
                else if(pageTarget) anchor=pagesView->viewport()->mapFromGlobal(
                    canvas->mapToGlobal(QPointF(wheel->position()).toPoint()));
                Paper *anchorCanvas=pageTarget?canvas:(activePaper?activePaper:paper);
                const QPointF globalPoint=pageTarget
                    ? canvas->mapToGlobal(wheel->position())
                    : pagesView->viewport()->mapToGlobal(anchor);
                const QPoint local=anchorCanvas->mapFromGlobal(globalPoint.toPoint());
                const QRectF ink=anchorCanvas->inkArea();
                const QPointF normalized{(local.x()-ink.left())/ink.width(),(local.y()-ink.top())/ink.height()};
                if(delta) zoomPages(std::pow(1.0015,delta),anchor,anchorCanvas,globalPoint,normalized);
                wheel->accept(); return true;
            }
        }
        const auto type = event->type();
        const bool press = type == QEvent::TabletPress || type == QEvent::MouseButtonPress;
        const bool move = type == QEvent::TabletMove || type == QEvent::MouseMove;
        const bool release = type == QEvent::TabletRelease || type == QEvent::MouseButtonRelease;
        if ((press || move || release) && (spaceDown || dragPaper->isChecked() || panning)) {
            const auto *pointer = static_cast<QSinglePointEvent *>(event);
            const QPoint position = pointer->globalPosition().toPoint();
            if (press && pointer->button() == Qt::LeftButton) {
                panning = true;
                panPosition = position;
            } else if (panning && move) {
                const QPoint delta = panPosition - position;
                panPosition = position;
                auto *horizontal = pagesView->horizontalScrollBar();
                auto *vertical = pagesView->verticalScrollBar();
                horizontal->setValue(horizontal->value() + delta.x());
                vertical->setValue(vertical->value() + delta.y());
            } else if (panning && release && pointer->button() == Qt::LeftButton) {
                panning = false;
            } else {
                return false;
            }
            event->accept();
            return true;
        }
        return false;
    }
    bool confirmDiscard() {
        if(!dirty) return true;
        const auto answer=QMessageBox::warning(this,"未保存的笔记","当前笔记有未保存的更改。",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel,QMessageBox::Save);
        if(answer==QMessageBox::Save) { saveNotebook(); return !dirty; }
        return answer==QMessageBox::Discard;
    }
    void clearCheckpoint() {
        recoveryTimer.stop();
        if (recoveryLock) recovery.remove(recoveryFile, *recoveryLock);
        dirty=false;
    }
    void scheduleCheckpoint() {
        dirty = true;
        if (!recoveryTimer.isActive()) recoveryTimer.start();
    }
    static constexpr int kLazyPdfPageThreshold = 16;
    void bindPdfSession(std::unique_ptr<PdfRenderSession> session) {
        pdfSession = std::move(session);
        if (!pdfSession) return;
        pdfSession->pageRendered = [this](int pdfPage, QByteArray png) {
            if (png.isEmpty()) return;
            for (auto &page : notebook.pages) {
                if (page.sourcePdfPage == pdfPage) page.sourcePagePng = png;
            }
            for (auto *w : pagesContainer->findChildren<QWidget*>()) {
                if (auto *canvas = dynamic_cast<Paper*>(w)) {
                    if (canvas->property("sourcePdfPage").toInt() == pdfPage) {
                        canvas->sourcePagePng = png;
                        canvas->update();
                    }
                }
            }
        };
    }
    void ensurePdfPageWindow(int centerIndex) {
        if (!pdfSession || !pdfSession->isOpen() || centerIndex < 0 || notebook.pages.isEmpty()) return;
        QHash<QString, Paper*> widgetsById;
        for (auto *w : pagesContainer->findChildren<QWidget*>()) {
            if (auto *canvas = dynamic_cast<Paper*>(w))
                widgetsById.insert(canvas->property("pageId").toString(), canvas);
        }
        const int radius = 3;
        const int keepRadius = 16;
        for (int offset = 0; offset <= radius; ++offset) {
            const QList<int> probes = offset == 0
                ? QList<int>{centerIndex}
                : QList<int>{centerIndex + offset, centerIndex - offset};
            for (int idx : probes) {
                if (idx < 0 || idx >= notebook.pages.size()) continue;
                const int pdfPage = notebook.pages.at(idx).sourcePdfPage;
                if (pdfPage >= 0 && notebook.pages.at(idx).sourcePagePng.isEmpty())
                    pdfSession->requestPage(pdfPage, offset <= 1);
            }
        }
        for (int idx = 0; idx < notebook.pages.size(); ++idx) {
            if (qAbs(idx - centerIndex) <= keepRadius) continue;
            auto &page = notebook.pages[idx];
            if (!page.sourcePagePng.isEmpty()) {
                page.sourcePagePng.clear();
                if (auto *canvas = widgetsById.value(page.id)) canvas->sourcePagePng.clear();
            }
        }
    }
    bool prepareLazySourcePages(Notebook &candidate, const QList<PdfPageInfo> &infos, QString *error) {
        if (infos.isEmpty()) {
            if (error) *error = "The PDF contains no pages";
            return false;
        }
        const auto hash = QCryptographicHash::hash(candidate.embeddedPdf, QCryptographicHash::Sha256).toHex();
        for (auto &page : candidate.pages) {
            if (page.sourcePdfPage < 0) continue;
            if (page.sourcePdfPage >= infos.size()) {
                if (error) *error = "Notebook page refers to a missing source PDF page";
                return false;
            }
            page.millimeters = infos[page.sourcePdfPage].sizeMillimeters;
            page.sourcePageCacheKey = QString::fromLatin1(hash) + ":" + QString::number(page.sourcePdfPage);
        }
        return true;
    }
    bool prepareSourcePages(Notebook &candidate, const QList<PdfRenderedPage> &rendered, QString *error) {
        if(candidate.embeddedPdf.isEmpty()) {
            for(const auto &page:candidate.pages) if(page.sourcePdfPage>=0) {
                if(error) *error="Notebook references PDF pages without embedded PDF bytes";
                return false;
            }
            return true;
        }
        if(rendered.isEmpty()) {
            if(error) *error="The PDF contains no pages";
            return false;
        }
        const auto hash=QCryptographicHash::hash(candidate.embeddedPdf,QCryptographicHash::Sha256).toHex();
        for(auto &page:candidate.pages) {
            if(page.sourcePdfPage<0) continue;
            if(page.sourcePdfPage>=rendered.size()) {
                if(error) *error="Notebook page refers to a missing source PDF page";
                return false;
            }
            page.millimeters=rendered[page.sourcePdfPage].sizeMillimeters;
            page.sourcePagePng=rendered[page.sourcePdfPage].png;
            page.sourcePageCacheKey=QString::fromLatin1(hash)+":"+QString::number(page.sourcePdfPage);
        }
        return true;
    }
    bool installNotebook(const Notebook &candidate, const QString &path, bool recovered,
                         std::unique_ptr<PdfRenderSession> lazySession = {}) {
        if(candidate.pages.isEmpty()) return false;
        clearCheckpoint();
        bindPdfSession(std::move(lazySession));
        tutor.reset(); expandedCheck.clear(); foldedQuestion.clear(); visibleAnchors.clear(); trial.resetInk(); delivery->clear();
        note->hide(); discussion->hide(); note->setParent(paper);
        activePaper=paper; context->setPaper(paper);
        loadingDocument=true; notebook=candidate; currentFile=path; pageId.clear();
        while(QLayoutItem *item=pagesLayout->takeAt(0)) {
            if(item->widget() && item->widget()!=paper) delete item->widget();
            delete item;
        }
        paper->setParent(pagesContainer);
        bool first=true;
        for(const auto &page:notebook.pages) {
            if(first) {
                first=false; pageId=page.id; paper->setProperty("pageId",page.id);
                paper->setProperty("sourcePdfPage",page.sourcePdfPage);
                paper->pageMillimeters=page.millimeters; paper->paperStyle=page.paper; paper->gridSpacing=page.gridSpacing;
                paper->ruledSpacing=page.ruledSpacing; paper->ruledWidth=page.ruledWidth; paper->ruledLength=page.ruledLength;
                paper->sourcePagePng=page.sourcePagePng; paper->sourcePageCacheKey=page.sourcePageCacheKey;
                paper->selection.clear(); paper->selectedRegion = {}; paper->setStrokes(page.strokes); paper->setDisplaySize({900,760}); pagesLayout->addWidget(paper);
            } else addPageWidget(page);
        }
        loadingDocument=false; dirty=recovered;
        const QString label = path.isEmpty() ? candidate.title : QFileInfo(path).fileName();
        setWindowTitle(recovered ? "墨伴 · 恢复 · "+label : "墨伴 · "+label);
        activePaper=paper; pageId=notebook.pages.first().id; context->setPaper(paper); refresh(); updatePageGeometry(); fitPages(); scrollPageIntoView(paper); restoreAnchor();
        ensurePdfPageWindow(0);
        return true;
    }
    bool loadNotebook(const Notebook &loaded, const QString &path, bool recovered) {
        Notebook candidate=loaded;
        if(!candidate.embeddedPdf.isEmpty()) {
            QString error;
            const auto infos=PdfDocument::inspect(candidate.embeddedPdf,&error);
            if(!infos) { QMessageBox::warning(this,recovered?"恢复失败":"打开失败",error); return false; }
            if (infos->size() > kLazyPdfPageThreshold) {
                if (!prepareLazySourcePages(candidate, *infos, &error)) {
                    QMessageBox::warning(this, recovered ? "恢复失败" : "打开失败", error);
                    return false;
                }
                auto session = std::make_unique<PdfRenderSession>(this);
                QList<PdfPageInfo> opened;
                if (!session->open(candidate.embeddedPdf, &opened, &error)) {
                    QMessageBox::warning(this, recovered ? "恢复失败" : "打开失败", error);
                    return false;
                }
                for (int i = 0; i < qMin(2, candidate.pages.size()); ++i) {
                    const int src = candidate.pages[i].sourcePdfPage;
                    if (src >= 0) candidate.pages[i].sourcePagePng = session->renderPageSync(src);
                }
                return installNotebook(candidate, path, recovered, std::move(session));
            }
            const auto result=PdfDocument::render(candidate.embeddedPdf,&error);
            if(!result) { QMessageBox::warning(this,recovered?"恢复失败":"打开失败",error); return false; }
            if(!prepareSourcePages(candidate,*result,&error)) {
                QMessageBox::warning(this,recovered?"恢复失败":"打开失败",error);
                return false;
            }
            return installNotebook(candidate,path,recovered);
        }
        QString error;
        if(!prepareSourcePages(candidate,{},&error)) {
            QMessageBox::warning(this,recovered?"恢复失败":"打开失败",error);
            return false;
        }
        return installNotebook(candidate,path,recovered);
    }
    QString documentDirectory() const {
        const QDir documents(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        const QString preferred = QSettings().value("files/defaultDirectory", documents.filePath("InkMate")).toString();
        if (QDir().mkpath(preferred)) return preferred;
        return documents.absolutePath();
    }
    void chooseDocumentDirectory() {
        const QString chosen = QFileDialog::getExistingDirectory(this, "选择默认文件夹", documentDirectory());
        if (!chosen.isEmpty()) QSettings().setValue("files/defaultDirectory", chosen);
    }
    void saveNotebook() {
        capturePage();
        QString path = currentFile;
        if (path.isEmpty()) path = QFileDialog::getSaveFileName(this,"保存墨伴笔记",QDir(documentDirectory()).filePath(notebook.title+".inkmate"), "墨伴笔记 (*.inkmate)");
        if(path.isEmpty()) return;
        if(!path.endsWith(".inkmate",Qt::CaseInsensitive)) path += ".inkmate";
        QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(notebook.toJson()).toJson(QJsonDocument::Indented))<0 || !file.commit()) {
            QMessageBox::warning(this,"保存失败","无法保存这份笔记。"); return;
        }
        currentFile=path; setWindowTitle("墨伴 · "+QFileInfo(path).fileName());
        clearCheckpoint();
    }
    void exportPdf() {
        capturePage();
        const QString path = QFileDialog::getSaveFileName(this, "导出批注 PDF", QDir(documentDirectory()).filePath(notebook.title + ".pdf"), "PDF 文档 (*.pdf)");
        if (path.isEmpty()) return;
        QString output = path;
        if (!output.endsWith(".pdf", Qt::CaseInsensitive)) output += ".pdf";
        QString error;
        if (!PdfExport::write(notebook, output, &error)) {
            QMessageBox::warning(this, "导出失败", error);
            return;
        }
        status->setText("已导出 PDF  ·  " + QFileInfo(output).fileName());
    }
    void newNotebook() {
        if(!confirmDiscard()) return;
        const QScopedValueRollback<bool> adjusting(adjustingView, true);
        clearCheckpoint();
        pdfSession.reset();
        tutor.reset(); expandedCheck.clear(); foldedQuestion.clear(); visibleAnchors.clear(); trial.resetInk(); delivery->clear();
        note->hide(); discussion->hide(); note->setParent(paper);
        activePaper=paper; context->setPaper(paper);
        while(QLayoutItem *item=pagesLayout->takeAt(0)) {
            if(item->widget() && item->widget()!=paper) delete item->widget();
            delete item;
        }
        notebook=Notebook::create(); pageId=notebook.pages.first().id; currentFile.clear();
        paper->setProperty("pageId",pageId); paper->setProperty("sourcePdfPage",-1);
        paper->pageMillimeters={297,210}; paper->paperStyle="blank"; paper->gridSpacing=8;
        paper->ruledSpacing=8; paper->ruledWidth=.3; paper->ruledLength=FullPaperWidth;
        paper->sourcePagePng.clear(); paper->sourcePageCacheKey.clear();
        paper->selection.clear(); paper->selectedRegion = {}; paper->setStrokes({}); paper->setDisplaySize({900,760}); pagesLayout->addWidget(paper); fitPages();
        dirty=false; setWindowTitle("墨伴 · 独立笔记"); context->setPaper(paper); refresh(); scrollPageIntoView(paper);
    }
    void openNotebook() {
        if(!confirmDiscard()) return;
        const QString path=QFileDialog::getOpenFileName(this,"打开墨伴笔记",documentDirectory(),"墨伴笔记 (*.inkmate)");
        if(path.isEmpty()) return;
        QFile file(path); if(!file.open(QIODevice::ReadOnly)) { QMessageBox::warning(this,"打开失败","无法读取笔记文件。"); return; }
        QJsonParseError parse; auto doc=QJsonDocument::fromJson(file.readAll(),&parse); QString error;
        auto loaded=Notebook::fromJson(doc.object(),&error);
        if(parse.error!=QJsonParseError::NoError || !loaded) { QMessageBox::warning(this,"打开失败",error.isEmpty()?parse.errorString():error); return; }
        loadNotebook(*loaded, path, false);
    }
    void importPdfNotebook() {
        const QString path=QFileDialog::getOpenFileName(this,"导入 PDF 讲义",documentDirectory(),"PDF 讲义 (*.pdf)");
        if(path.isEmpty()) return;
        QFile file(path);
        if(!file.open(QIODevice::ReadOnly)) { QMessageBox::warning(this,"导入失败","无法读取 PDF 讲义。"); return; }
        Notebook imported;
        imported.id=freshId(); imported.title=QFileInfo(path).completeBaseName(); imported.embeddedPdf=file.readAll();
        QString error;
        const auto infos = PdfDocument::inspect(imported.embeddedPdf, &error);
        if (!infos) { QMessageBox::warning(this, "导入失败", error); return; }
        if (infos->size() > kLazyPdfPageThreshold) {
            imported.pages.clear();
            for (int index = 0; index < infos->size(); ++index) {
                NotebookPage page;
                page.id = freshId();
                page.sourcePdfPage = index;
                page.millimeters = infos->at(index).sizeMillimeters;
                imported.pages.append(page);
            }
            if (!prepareLazySourcePages(imported, *infos, &error)) { QMessageBox::warning(this, "导入失败", error); return; }
            if (!confirmDiscard()) return;
            auto session = std::make_unique<PdfRenderSession>(this);
            QList<PdfPageInfo> opened;
            if (!session->open(imported.embeddedPdf, &opened, &error)) {
                QMessageBox::warning(this, "导入失败", error);
                return;
            }
            for (int i = 0; i < qMin(2, imported.pages.size()); ++i)
                imported.pages[i].sourcePagePng = session->renderPageSync(i);
            installNotebook(imported, {}, false, std::move(session));
            if (notebook.id == imported.id) scheduleCheckpoint();
            setWindowTitle("墨伴 · " + imported.title);
            return;
        }
        const auto rendered=PdfDocument::render(imported.embeddedPdf,&error);
        if(!rendered) { QMessageBox::warning(this,"导入失败",error); return; }
        imported.pages.clear();
        for(int index=0;index<rendered->size();++index) {
            NotebookPage page;
            page.id=freshId(); page.sourcePdfPage=index;
            page.millimeters=rendered->at(index).sizeMillimeters;
            imported.pages.append(page);
        }
        if(!prepareSourcePages(imported,*rendered,&error)) { QMessageBox::warning(this,"导入失败",error); return; }
        if(!confirmDiscard()) return;
        installNotebook(imported,{},false);
        if (notebook.id == imported.id) scheduleCheckpoint();
        setWindowTitle("墨伴 · "+imported.title);
    }
    Paper *addPageWidget(const NotebookPage &page, int layoutIndex = -1) {
        auto *canvas=new Paper(pagesContainer); canvas->setObjectName("notebookPage");
        if (dragPaper->isChecked()) canvas->setCursor(Qt::OpenHandCursor);
        canvas->setProperty("pageId",page.id);
        canvas->setProperty("sourcePdfPage",page.sourcePdfPage);
        canvas->pageMillimeters=page.millimeters; canvas->paperStyle=page.paper; canvas->gridSpacing=page.gridSpacing;
        canvas->ruledSpacing=page.ruledSpacing; canvas->ruledWidth=page.ruledWidth; canvas->ruledLength=page.ruledLength;
        canvas->sourcePagePng=page.sourcePagePng; canvas->sourcePageCacheKey=page.sourcePageCacheKey;
        canvas->setStrokes(page.strokes); canvas->tool=paper->tool;
        canvas->brushAppearance=brushes->appearance(canvas->tool);
        canvas->setDisplaySize({900,760});
        if (layoutIndex < 0) pagesLayout->addWidget(canvas);
        else pagesLayout->insertWidget(layoutIndex,canvas);
        updatePageGeometry();
        canvas->changed=[this,canvas,pageIdForPage=page.id]{
            for(auto &entry:notebook.pages) if(entry.id==pageIdForPage) {
                entry.strokes=canvas->strokes; entry.millimeters=canvas->pageMillimeters;
                entry.paper=canvas->paperStyle; entry.gridSpacing=canvas->gridSpacing;
                entry.ruledSpacing=canvas->ruledSpacing; entry.ruledWidth=canvas->ruledWidth;
                entry.ruledLength=canvas->ruledLength;
            }
            if(canvas==activePaper) refresh();
        };
        canvas->inkChanged=[this,canvas]{ refreshStaleAnchors(canvas); scheduleCheckpoint(); if(canvas==activePaper) context->inkChanged(); };
        canvas->trialEvent=paper->trialEvent;
        canvas->paletteRequested=paper->paletteRequested;
        canvas->installEventFilter(this);
        canvas->setFocusPolicy(Qt::StrongFocus);
        canvas->selected=[this,canvas]{ selectionChanged(canvas); };
        return canvas;
    }
    void followViewportPage() {
        if (loadingDocument || adjustingView || !pagesLayout->count()) return;
        auto *bar = pagesView->verticalScrollBar();
        const int center = pagesContainer->mapFrom(pagesView->viewport(), pagesView->viewport()->rect().center()).y();
        int bestDistance = std::numeric_limits<int>::max();
        Paper *nearest = nullptr;
        for (int i = 0; i < pagesLayout->count(); ++i) {
            auto *page = static_cast<Paper *>(pagesLayout->itemAt(i)->widget());
            const QRect bounds = page->geometry();
            const int distance = qMax(0, qMax(bounds.top()-center, center-bounds.bottom()));
            if (distance < bestDistance) { nearest = page; bestDistance = distance; }
        }
        if (bar->value() == bar->minimum()) nearest = static_cast<Paper *>(pagesLayout->itemAt(0)->widget());
        else if (bar->value() == bar->maximum()) nearest = static_cast<Paper *>(pagesLayout->itemAt(pagesLayout->count()-1)->widget());
        if (nearest) activatePage(nearest->property("pageId").toString(), false);
    }
    void scrollPageIntoView(Paper *canvas) {
        pagesLayout->activate(); pagesContainer->adjustSize(); pagesContainer->updateGeometry();
        QPointer<Paper> requested=canvas;
        QTimer::singleShot(0,this,[this,requested]{
            if(!requested || requested!=activePaper) return;
            const QScopedValueRollback<bool> adjusting(adjustingView, true);
            pagesLayout->activate(); pagesContainer->adjustSize();
            QApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
            const int pageTop=requested->mapTo(pagesContainer,QPoint(0,0)).y();
            pagesView->ensureWidgetVisible(requested,0,12);
            pagesView->verticalScrollBar()->setValue(pageTop);
            positionNote();
        });
    }
    void activatePage(const QString &id, bool scroll = true) {
        Paper *canvas=paper;
        for(auto *widget:pagesContainer->findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget)) if(candidate->property("pageId").toString()==id) {canvas=candidate;break;}
        if(activePaper==canvas) return;
        if(activePaper) { activePaper->selection.clear(); activePaper->selectedRegion = {}; activePaper->update(); }
        trial.resetInk();
        activePaper=canvas; pageId=id;
        if(activePaper->tool==Tool::Pen || activePaper->tool==Tool::Marker) brushes->setTool(activePaper->tool);
        note->hide(); discussion->hide();
        note->setParent(activePaper);
        for(auto *widget:pagesContainer->findChildren<QWidget*>()) if(auto *candidate=dynamic_cast<Paper*>(widget)) candidate->tool=paper->tool;
        context->setPaper(activePaper); restoreAnchor(); refresh();
        for (int i = 0; i < notebook.pages.size(); ++i) {
            if (notebook.pages.at(i).id == id) { ensurePdfPageWindow(i); break; }
        }
        if (scroll) scrollPageIntoView(activePaper);
    }
    void addNotebookPage() {
        capturePage(); NotebookPage page; page.id=freshId();
        if (!notebook.pages.isEmpty()) {
            const auto &previous = notebook.pages.last();
            page.millimeters = previous.millimeters;
            page.paper = previous.paper;
            page.gridSpacing = previous.gridSpacing;
            page.ruledSpacing = previous.ruledSpacing;
            page.ruledWidth = previous.ruledWidth;
            page.ruledLength = previous.ruledLength;
        }
        notebook.pages.append(page); scheduleCheckpoint(); auto *canvas=addPageWidget(page); pagesContainer->adjustSize(); activatePage(page.id); canvas->setFocus();
    }
    void insertNotebookPageAfterActive() {
        const auto current = std::find_if(notebook.pages.cbegin(),notebook.pages.cend(),
            [this](const NotebookPage &page){ return page.id==pageId; });
        if (current == notebook.pages.cend() || !activePaper) return;
        const int index = int(std::distance(notebook.pages.cbegin(),current)) + 1;
        capturePage();
        NotebookPage page;
        page.id=freshId();
        page.millimeters=activePaper->pageMillimeters;
        page.paper="blank";
        notebook.pages.insert(index,page);
        scheduleCheckpoint();
        auto *canvas=addPageWidget(page,index);
        pagesContainer->adjustSize();
        activatePage(page.id);
        canvas->setFocus();
    }
    void checkpointNotebook() {
        if (!dirty || !recoveryLock) return;
        capturePage();
        QString error;
        if (recovery.write(recoveryFile, notebook, *recoveryLock, currentFile, &error)) {
            status->setToolTip(QString("PID %1 · 恢复点已更新").arg(QCoreApplication::applicationPid()));
        }
    }
    void offerRecovery() {
        const auto candidates = recovery.pending();
        for (const auto &candidate : candidates) {
            if (candidate == recoveryFile) continue;
            auto claim = recovery.acquire(candidate);
            if (!claim) continue;
            Notebook saved; QString sourcePath;
            if (!recovery.read(candidate, &saved, &sourcePath)) continue;
            const auto answer = QMessageBox::question(this, "发现可恢复笔记",
                QString("是否恢复 %1 的未保存进度？").arg(saved.title),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
            if (answer == QMessageBox::Yes) {
                if (!loadNotebook(saved, sourcePath, true)) continue;
                recoveryLock = std::move(claim);
                recoveryFile = candidate;
                break;
            } else {
                recovery.remove(candidate, *claim);
                claim.reset();
            }
        }
    }
protected:
    void closeEvent(QCloseEvent *event) override { if(confirmDiscard()) { clearCheckpoint(); event->accept(); } else event->ignore(); }
    QMap<QString, QAction*> shortcutActions;
    QMenu *toolsMenu;
    QAction *shortcutSettingsAction;
    void positionNote() {
        if (!note->isVisible()) return;
        note->layout()->activate();
        const int preferred=note->layout()->totalHeightForWidth(note->width());
        note->resize(note->width(), preferred > 0 ? preferred : note->sizeHint().height());
        const auto *viewport=pagesView->viewport();
        const QPoint viewportOrigin=activePaper->mapFromGlobal(viewport->mapToGlobal(QPoint(0,0)));
        QRect visible(viewportOrigin,viewport->size());
        visible=visible.intersected(activePaper->rect());
        if(visible.isEmpty()) return;
        const int minX=visible.left()+8, maxX=qMax(minX,visible.right()-note->width()-8);
        const int desiredX=qRound(activePaper->inkArea().right())+15;
        const int x=qBound(minX,desiredX,maxX);
        const int minY=visible.top()+8, maxY=qMax(minY,visible.bottom()-note->height()-8);
        auto bounds=activePaper->selectionBounds();
        if (bounds.isEmpty()) {
            if (const auto *a=currentAnchor()) {
                const auto area=activePaper->inkArea();
                bounds.moveCenter({area.left()+a->region.center().x()*area.width(),
                                   area.top()+a->region.center().y()*area.height()});
            }
        }
        const int desiredY=qRound(bounds.center().y()-note->height()/2);
        note->move(x,qBound(minY,desiredY,maxY));
        note->raise();
    }
    void refresh() {
        int index=1; for(int i=0;i<notebook.pages.size();++i) if(notebook.pages[i].id==pageId) index=i+1;
        const QString suffix = activePaper->selection.isEmpty() && activePaper->selectedRegion.isValid()
            ? QStringLiteral("已框选讲义区域")
            : QString("圈中 %1 笔").arg(activePaper->selection.size());
        status->setText(QString("%1     ·     第 %2 页 / %3 页     ·     %4 笔     ·     %5")
            .arg(activePaper->inputStatus).arg(index).arg(notebook.pages.size()).arg(activePaper->strokes.size()).arg(suffix));
        previousPage->setEnabled(index > 1);
        nextPage->setEnabled(index < notebook.pages.size());
        if(toolStatus) {
            QString name;
            switch(activePaper->tool) {
            case Tool::Pen: name="钢笔"; break;
            case Tool::Marker: name="荧光笔"; break;
            case Tool::Eraser: name="整笔擦"; break;
            case Tool::Lasso: name="圈选"; break;
            }
            const auto appearance=brushes->appearance(activePaper->tool);
            const QString brush=(activePaper->tool==Tool::Pen || activePaper->tool==Tool::Marker)
                ? QString(" · %1 · %2 px").arg(appearance.color.name(QColor::HexRgb)).arg(appearance.width,0,'f',1)
                : QString();
            toolStatus->setText(dragPaper->isChecked() ? QString("拖动纸面 · 选笔继续写") : "当前工具："+name+brush);
            toolStatus->setToolTip(toolStatus->text());
        }
        if (!context->error().isEmpty()) status->setText(status->text()+"     ·     "+context->error());
        undoAction->setEnabled(activePaper->canUndo()); redoAction->setEnabled(activePaper->canRedo());
    }
    Annotation *currentAnchor() {
        const auto id = visibleAnchors.value(pageId);
        for (auto &a : notebook.annotations)
            if (a.pageId == pageId && a.anchorId == id) return &a;
        return nullptr;
    }
    void notice(const QString &text) {
        delivery->setText(text);
        deliveryTimer.start(4500);
    }
    void displayAnchor(const Annotation &a) {
        const bool waiting = tutor.busy(a);
        const bool done = a.status == "understood";
        const bool compact = done ? expandedCheck != a.anchorId : foldedQuestion == a.anchorId;
        if (compact) discussion->hide();
        marker->setText(compact ? (done ? "✓" : "?") : (done ? "✓  已理解 · 收起" : "?  页边批注 · 收起"));
        marker->setAccessibleName(compact ? "展开页边批注" : "收起页边批注");
        note->setFixedWidth(compact ? 38 : 232);
        card->setVisible(!compact);
        QString text = a.correctedText.value_or(a.tentativeText);
        if (text.isEmpty() && !a.stale) {
            const auto ocr=context->snapshot()["ocr"].toObject();
            if (ocr["status"]=="current") {
                QStringList selected;
                for (auto line : ocr["lines"].toArray()) {
                    const auto row=line.toObject();
                    for (auto id : row["strokeIds"].toArray())
                        if (a.strokeIds.contains(id.toInt())) { selected << row["text"].toString(); break; }
                }
                text=selected.join(" ");
            }
        }
        transcript->setProperty("fullText",text);
        const QString prefix = a.correctedText ? QStringLiteral("已纠正  ")
            : (a.strokeIds.isEmpty() && a.region.isValid()) ? QStringLiteral("讲义选区  ") : QStringLiteral("暂定转写  ");
        transcript->setText(prefix +
                            (text.isEmpty() ? QString("待确认") : transcript->fontMetrics().elidedText(text,Qt::ElideRight,139)));
        transcript->setToolTip(Qt::convertFromPlainText(text));
        sources->setVisible(!a.lectureRefs.isEmpty());
        for (int i=0;i<links.size();++i) {
            auto *link=links.at(i);
            link->setVisible(i<a.lectureRefs.size());
            if (i>=a.lectureRefs.size()) continue;
            const auto &ref=a.lectureRefs.at(i);
            link->setText(QString("第%1页").arg(ref.pageIndex+1));
            link->setProperty("pdfPage",ref.pageIndex);
            link->setToolTip(Qt::convertFromPlainText(ref.label+"\n"+ref.snippet));
        }
        updatePairing(a);
        QStringList lines;
        if (a.stale) lines << "基于旧笔迹";
        if (waiting) lines << "等待墨伴回复…";
        else if (a.retryPending) lines << (TutorScheduler::backend().isEmpty()
            ? "离线 · 请在「笔记」设置后端地址，待重试" : "离线或请求失败 · 待重试");
        if (!a.hint.isEmpty()) lines << a.hint;
        hint->setText(lines.join("\n"));
        retry->setVisible(a.stale || (a.retryPending && !waiting));
        retry->setText(a.stale ? "按新笔迹重审" : a.retryQuestion ? "重试追问" : "重试提示");
        correct->setEnabled(!a.stale);
        understood->setChecked(done);
        understood->setText(done ? "重新打开" : "✓ 已理解");
        send->setEnabled(!waiting && !a.stale);
        question->setReadOnly(waiting && a.retryQuestion);
        if (question->text() != a.draft) question->setText(a.draft);
        note->show();
        positionNote();
        if (discussion->isVisible()) updateThread();
    }
    void updatePairing(const Annotation &a) {
        const auto digits=tutor.pairCode(a);
        code->setVisible(!digits.isEmpty());
        code->setText("配对码  " + digits);
        const bool ready=!a.stale && !tutor.busy(a) && !tutor.syncing(a);
        pairButton->setText(digits.isEmpty() ? "跨端接力" : "重新配对");
        pairButton->setEnabled(ready);
        syncButton->setVisible(!digits.isEmpty());
        syncButton->setEnabled(ready);
    }
    void configureBackend() {
        const auto overrideUrl=qEnvironmentVariable("INKMATE_BACKEND_URL").trimmed();
        if (!overrideUrl.isEmpty()) {
            QMessageBox::information(this,"后端地址","当前由 INKMATE_BACKEND_URL 指定。清除该环境变量后可使用应用设置。");
            return;
        }
        bool ok=false;
        QString url=QInputDialog::getText(this,"后端地址",
            "默认 http://127.0.0.1:8787 会随应用自动启停；留空即可切换离线。\n受信任的远端地址须用 HTTPS。",
            QLineEdit::Normal,TutorScheduler::backend(),&ok).trimmed();
        if (!ok) return;
        while (url.endsWith('/')) url.chop(1);
        if (!url.isEmpty() && !TutorScheduler::validBackend(url)) {
            QMessageBox::warning(this,"地址无效","请输入 HTTPS 地址或 http://127.0.0.1:8787 这样的本机地址。");
            return;
        }
        if (url==TutorScheduler::backend()) return;
        QSettings().setValue("tutor/backend",url);
        tutor.reset();
        if (backendUrlChanged) backendUrlChanged(url);
        if (const auto *a=currentAnchor()) displayAnchor(*a);
        notice(url.isEmpty() ? "已切换离线模式" : "后端地址已保存，待发送内容请手动重试");
    }
    void configureProviders() {
        auto url = TutorScheduler::backend();
        if (url.isEmpty()) {
            configureBackend();
            url = TutorScheduler::backend();
            if (url.isEmpty()) return;
        }
        ProviderDialog dialog(url, this);
        dialog.exec();
    }
    void refreshStaleAnchors(Paper *canvas) {
        if (!canvas) return;
        const auto targetPageId = canvas->property("pageId").toString();
        for (auto &a : notebook.annotations) {
            if (a.pageId != targetPageId || a.stale || a.strokeIds.isEmpty()) continue;
            if (Annotation::geometryHash(canvas->strokes, a.strokeIds) == a.anchorHash) continue;
            a.stale = true;
            if (canvas == activePaper && visibleAnchors.value(pageId) == a.anchorId)
                displayAnchor(a);
        }
    }
    void restoreAnchor() {
        if (!visibleAnchors.contains(pageId))
            for (const auto &a : std::as_const(notebook.annotations))
                if (a.pageId == pageId) visibleAnchors[pageId] = a.anchorId;
        if (auto *a = currentAnchor()) {
            if (a->strokeIds.isEmpty() && a->region.isValid()) {
                activePaper->selection.clear();
                activePaper->selectedRegion = a->region;
            } else {
                activePaper->selectedRegion = {};
                activePaper->selection = a->stale ? QList<int>{} : a->strokeIds;
            }
            activePaper->update();
            displayAnchor(*a);
        }
    }
    void selectionChanged(Paper *canvas) {
        if (canvas != activePaper) return;
        discussion->hide();
        const bool hasPdfRegion = canvas->selection.isEmpty() && canvas->selectedRegion.isValid() &&
            canvas->selectedRegion.width() > 0 && canvas->selectedRegion.height() > 0;
        if (canvas->selection.isEmpty() && !hasPdfRegion) { note->hide(); return; }
        if (!canvas->selection.isEmpty()) {
            auto ids = canvas->selection;
            std::sort(ids.begin(), ids.end());
            const auto hash = Annotation::geometryHash(canvas->strokes, ids);
            if (hash.isEmpty()) return;
            for (auto &a : notebook.annotations) {
                if (a.pageId == pageId && a.strokeIds == ids && a.anchorHash == hash && !a.stale) {
                    visibleAnchors[pageId] = a.anchorId;
                    displayAnchor(a);
                    return;
                }
            }
            Annotation a;
            a.anchorId = freshId();
            a.pageId = pageId;
            a.strokeIds = ids;
            a.anchorHash = hash;
            for (const auto &stroke : std::as_const(canvas->strokes))
                if (ids.contains(stroke.id)) a.region |= inkBounds(stroke);
            visibleAnchors[pageId] = a.anchorId;
            notebook.annotations.append(a);
            tutor.request(notebook.annotations.last(), *canvas, context->snapshot(), {}, true);
            return;
        }
        const int sourcePdfPage = canvas->property("sourcePdfPage").isValid() ? canvas->property("sourcePdfPage").toInt() : -1;
        const auto hash = Annotation::regionHash(sourcePdfPage, canvas->selectedRegion);
        if (hash.isEmpty()) return;
        for (auto &a : notebook.annotations) {
            if (a.pageId == pageId && a.strokeIds.isEmpty() && a.anchorHash == hash && !a.stale) {
                visibleAnchors[pageId] = a.anchorId;
                displayAnchor(a);
                return;
            }
        }
        Annotation a;
        a.anchorId = freshId();
        a.pageId = pageId;
        a.region = canvas->selectedRegion;
        a.anchorHash = hash;
        visibleAnchors[pageId] = a.anchorId;
        notebook.annotations.append(a);
        tutor.request(notebook.annotations.last(), *canvas, context->snapshot(), {}, true);
    }
    void updateThread() {
        const auto *a = currentAnchor();
        if (!a) return;
        QStringList messages;
        if (!a->hint.isEmpty()) messages.append("墨伴\n" + a->hint);
        for (const auto &msg : a->messages)
            messages.append((msg.role == "learner" ? "我\n" : "墨伴\n") + msg.text);
        history->setPlainText(messages.join("\n\n"));
        history->moveCursor(QTextCursor::End);
    }
    void showThread() {
        const auto *a = currentAnchor();
        if (!a) return;
        crop->clear();
        if (!a->stale) {
            if (a->strokeIds.isEmpty() && tutor.ensurePageRendered) tutor.ensurePageRendered(*activePaper);
            const auto image = a->strokeIds.isEmpty()
                ? activePaper->regionImage(a->region)
                : activePaper->strokeImage(a->strokeIds);
            crop->setPixmap(QPixmap::fromImage(image).scaled(220,70,Qt::KeepAspectRatio,Qt::SmoothTransformation));
        }
        discussion->show();
        updateThread(); question->setFocus();
    }
    void observeCanvas(Paper *canvas, bool enabled) {
        canvas->trialEvent = {};
        if (enabled) canvas->trialEvent = [this](TrialLog::Event event, QRectF region){ trial.observe(event, region); };
    }
    QString latestTrialPath() const {
        if (!trial.path().isEmpty() && QFileInfo::exists(trial.path())) return trial.path();
        const QDir dir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/trials");
        if (!dir.exists()) return {};
        const auto files = dir.entryInfoList({"*.jsonl"}, QDir::Files, QDir::Time);
        return files.isEmpty() ? QString{} : files.first().absoluteFilePath();
    }
    void setupTrial(QMenu *menu) {
        auto *toggle = toolsMenu->addAction("试写记录");
        toggle->setObjectName("trialLog");
        toggle->setCheckable(true);
        menu->addAction(toggle);
        auto *exportLog = toolsMenu->addAction("导出试写记录…");
        exportLog->setObjectName("exportTrialLog");
        menu->addAction(exportLog);
        exportLog->setEnabled(!latestTrialPath().isEmpty());
        trial.failed = [this,toggle]{
            notice("记录写入失败，已停止");
            QTimer::singleShot(0, toggle, [toggle]{ toggle->setChecked(false); });
        };
        connect(toggle,&QAction::toggled,this,[this,toggle,exportLog](bool enabled){
            if (enabled) {
                if (QMessageBox::question(this,"试写记录",
                    "仅在本机记录停顿、擦改、撤销、圈选、纠错和理解的时间。不记录笔迹或文字，不上传。开始记录？",
                    QMessageBox::Yes|QMessageBox::No,QMessageBox::No) != QMessageBox::Yes) {
                    toggle->setChecked(false);
                    return;
                }
                const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/trials";
                if (!trial.start(dir)) { notice("无法保存试写记录"); toggle->setChecked(false); return; }
                exportTrialBtn->hide();
                exportLog->setEnabled(false);
            } else {
                trial.stop();
                const bool hasFile = !latestTrialPath().isEmpty();
                exportLog->setEnabled(hasFile);
                exportTrialBtn->setVisible(hasFile);
                if (hasFile)
                    notice("试写记录已停止，可点右下角「导出试写记录…」保存 JSONL");
            }
            recording->setVisible(enabled);
            for (auto *w : pagesContainer->findChildren<QWidget*>())
                if (auto *canvas = dynamic_cast<Paper*>(w)) observeCanvas(canvas, enabled);
        });
        auto runExport = [this]{
            const auto sourcePath = latestTrialPath();
            if (sourcePath.isEmpty()) { notice("暂无可导出的试写记录"); return; }
            if (QMessageBox::question(this,"导出试写记录","试写者是否同意导出本次记录的事件时间与停顿时长？",
                                      QMessageBox::Yes|QMessageBox::No,QMessageBox::No) != QMessageBox::Yes) return;
            const auto path = QFileDialog::getSaveFileName(this,"导出试写记录",QDir(documentDirectory()).filePath("trial.jsonl"),"JSON Lines (*.jsonl)");
            if (path.isEmpty()) return;
            QFile src(sourcePath);
            QSaveFile dst(path);
            if (!src.open(QIODevice::ReadOnly) || !dst.open(QIODevice::WriteOnly) ||
                dst.write(src.readAll()) < 0 || !dst.commit()) {
                notice("导出失败，请检查文件权限");
                return;
            }
            notice("已导出试写记录 · " + QFileInfo(path).fileName());
        };
        connect(exportLog, &QAction::triggered, this, runExport);
        connect(exportTrialBtn, &QPushButton::clicked, this, runExport);
    }
    void editShortcuts() {
        QDialog dialog(this);
        dialog.setObjectName("shortcutDialog");
        dialog.setWindowTitle("键盘快捷键");
        auto *layout = new QVBoxLayout(&dialog);
        auto *form = new QFormLayout;
        QMap<QString, QKeySequenceEdit*> editors;
        for (auto it=shortcutActions.cbegin(); it!=shortcutActions.cend(); ++it) {
            auto *editor = new QKeySequenceEdit(it.value()->shortcut(), &dialog);
            editor->setObjectName("shortcut_"+it.key());
            editors.insert(it.key(), editor);
            form->addRow(it.value()->text(), editor);
        }
        layout->addLayout(form);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel, &dialog);
        if (auto *save=buttons->button(QDialogButtonBox::Save)) save->setObjectName("shortcutSave");
        layout->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        connect(buttons,&QDialogButtonBox::accepted,&dialog,[this,&dialog,editors]{
            QMap<QKeySequence,QString> owners;
            for (auto it=editors.cbegin(); it!=editors.cend(); ++it) {
                const auto sequence=it.value()->keySequence();
                if (sequence.isEmpty()) continue;
                if (owners.contains(sequence)) {
                    QMessageBox::warning(&dialog,"快捷键冲突",
                        QString("%1 与 %2 使用了相同快捷键 %3。")
                            .arg(shortcutActions.value(owners.value(sequence))->text(),
                                 shortcutActions.value(it.key())->text(),
                                 sequence.toString(QKeySequence::NativeText)));
                    return;
                }
                owners.insert(sequence,it.key());
            }
            QSettings settings;
            for (auto it=editors.cbegin(); it!=editors.cend(); ++it) {
                QAction *action=shortcutActions.value(it.key());
                action->setShortcut(it.value()->keySequence());
                updateShortcutPresentation(action);
                settings.setValue(shortcutSettingKey(action),action->shortcut().toString(QKeySequence::PortableText));
            }
            dialog.accept();
        });
        dialog.exec();
    }
protected:
    bool eventFilter(QObject *watched,QEvent *event) override {
        if (documentMenu && documentMenu->isVisible() &&
            (event->type()==QEvent::TabletPress || event->type()==QEvent::MouseButtonPress)) {
            const auto *pointer=static_cast<QSinglePointEvent *>(event);
            if (pointer->button()==Qt::MiddleButton || pointer->button()==Qt::BackButton) {
                documentMenu->close();
                event->accept();
                return true;
            }
        }
        if (watched==documentMenu) {
            if (event->type()==QEvent::TabletPress || event->type()==QEvent::TabletRelease) {
                const auto *pen=static_cast<QTabletEvent *>(event);
                if (pen->button()==Qt::LeftButton) {
                    const bool pressed=event->type()==QEvent::TabletPress;
                    QMouseEvent tap(pressed ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease,
                                    pen->position(),pen->globalPosition(),Qt::LeftButton,
                                    pressed ? Qt::LeftButton : Qt::NoButton,pen->modifiers());
                    QApplication::sendEvent(documentMenu,&tap);
                    event->accept(); return true;
                }
            }
        }
        if(handleMarginInk(watched,event)) return true;
        if(handleViewEvent(watched,event)) return true;
        if((watched==pagesView || watched==pagesView->viewport()) && event->type()==QEvent::Resize) updatePageGeometry();
        if(auto *canvas=dynamic_cast<Paper*>(watched)) {
            if(event->type()==QEvent::Resize && canvas==activePaper) positionNote();
            if (event->type()==QEvent::FocusIn) {
                const auto reason=static_cast<QFocusEvent *>(event)->reason();
                if (reason==Qt::TabFocusReason || reason==Qt::BacktabFocusReason || reason==Qt::OtherFocusReason)
                    activatePage(canvas->property("pageId").toString());
            }
            if (event->type()==QEvent::MouseButtonPress || event->type()==QEvent::TabletPress) {
                if (static_cast<QSinglePointEvent *>(event)->button()==Qt::LeftButton && !spaceDown)
                    activatePage(canvas->property("pageId").toString(), false);
            }
        }
        return QMainWindow::eventFilter(watched,event);
    }
public:
    std::function<void(const QString &)> backendUrlChanged;
    explicit Desk(TutorScheduler::Transport transport = {}) : tutor(notebook, std::move(transport)) {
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
            QFrame#note QPushButton { padding: 4px 6px; background: #f7fbf5; }
            QFrame#note QPushButton#ask, QFrame#note QPushButton#anchorMarker { background: #275b4d; color: white; }
            QFrame#note QPushButton#lectureRef { background: transparent; color: #175c50; padding: 2px; text-decoration: underline; }
            QFrame#note QPushButton:disabled { color: #819087; }
            QFrame#note QLabel, QWidget#thread QLabel, QLabel#docTitle, QLabel#status { color: #294b40; }
            QWidget#thread { background: #f7f8f2; border-radius: 8px; }
            QTextEdit, QLineEdit { background: #fffdf8; color: #263d35; border: 1px solid #ccd5c8; padding: 6px; }
        )");

        tools->setMovable(false); addToolBar(tools);
        auto group = new QActionGroup(this);
        auto registerShortcut = [&](QAction *action,QString id,QString defaultKey) {
            if (action->objectName().isEmpty()) action->setObjectName("shortcut_"+id);
            QSettings settings;
            action->setShortcut(QKeySequence::fromString(
                settings.value(shortcutSettingKey(action),defaultKey).toString(),QKeySequence::PortableText));
            updateShortcutPresentation(action);
            shortcutActions.insert(id,action);
        };
        auto addTool = [&](QString label,QString key,Tool mode,QString id) {
            QAction *a=tools->addAction(label); a->setCheckable(true); registerShortcut(a,id,key);
            group->addAction(a); addAction(a); implements.append(a);
            connect(a,&QAction::triggered,this,[this,mode]{
                for(auto *widget:pagesContainer->findChildren<QWidget*>()) if(auto *canvas=dynamic_cast<Paper*>(widget)) canvas->tool=mode;
                if(mode==Tool::Pen || mode==Tool::Marker) {
                    brushes->setTool(mode);
                    for(auto *widget:pagesContainer->findChildren<QWidget*>())
                        if(auto *canvas=dynamic_cast<Paper*>(widget)) canvas->brushAppearance=brushes->appearance(mode);
                }
                refresh();
            });
        };
        addTool("钢笔","P",Tool::Pen,"pen"); addTool("荧光笔","H",Tool::Marker,"marker");
        addTool("整笔擦","E",Tool::Eraser,"eraser"); addTool("圈选","S",Tool::Lasso,"lasso");
        implements.first()->setChecked(true); tools->addSeparator();
        undoAction=tools->addAction("撤销"); registerShortcut(undoAction,"undo",QKeySequence(QKeySequence::Undo).toString(QKeySequence::PortableText));
        redoAction=tools->addAction("重做"); registerShortcut(redoAction,"redo",QKeySequence(QKeySequence::Redo).toString(QKeySequence::PortableText));
        connect(undoAction,&QAction::triggered,this,[this]{activePaper->undo();});
        connect(redoAction,&QAction::triggered,this,[this]{activePaper->redo();});
        toolsMenu=menuBar()->addMenu("工具");
        for (auto *action : implements) toolsMenu->addAction(action);
        toolsMenu->addSeparator(); toolsMenu->addAction(undoAction); toolsMenu->addAction(redoAction);
        toolsMenu->addSeparator();
        shortcutSettingsAction=toolsMenu->addAction("设置快捷键…");
        shortcutSettingsAction->setObjectName("shortcutSettings");
        connect(shortcutSettingsAction,&QAction::triggered,this,&Desk::editShortcuts);

        auto desk=new QWidget; desk->setObjectName("desk"); setCentralWidget(desk);
        auto column=new QVBoxLayout(desk); column->setContentsMargins(22,16,22,10);
        brushes=new BrushPanel(desk);
        brushes->setVisible(false);
        brushPanelAction=tools->addAction("笔触设置");
        brushPanelAction->setObjectName("toggleBrushPanel");
        brushPanelAction->setCheckable(true);
        brushPanelAction->setToolTip("展开笔触设置");
        connect(brushPanelAction,&QAction::toggled,this,[this](bool open){
            brushes->setVisible(open);
            brushPanelAction->setText(open?"收起笔触":"笔触设置");
            brushPanelAction->setToolTip(open?"收起笔触设置":"展开笔触设置");
        });
        toolStatus=new QLabel; toolStatus->setObjectName("toolStatus");
        toolStatus->setAccessibleName("当前工具和笔触");
        toolStatus->setMinimumWidth(210);
        paper->brushAppearance=brushes->appearance(Tool::Pen);
        brushes->appearanceChanged=[this](Tool tool,BrushAppearance appearance){
            for(auto *widget:pagesContainer->findChildren<QWidget*>())
                if(auto *canvas=dynamic_cast<Paper*>(widget)) if(canvas->tool==tool) canvas->brushAppearance=appearance;
            refresh();
        };
        auto head=new QHBoxLayout;
        auto title=new QLabel("墨伴   /   草稿纸"); title->setObjectName("docTitle");
        QFont heading=title->font(); heading.setPointSize(19); heading.setBold(true); title->setFont(heading);
        head->addWidget(title); head->addStretch();
        documentMenu=new QMenu("笔记",this);
        documentMenu->setObjectName("notebookMenu");
        documentMenu->installEventFilter(this);
        paper->paletteRequested=[this](QPoint at){
            if (!documentMenu->isVisible()) documentMenu->popup(at);
        };
        auto pageAction = [&](const QString &label, int offset) {
            QAction *action = documentMenu->addAction(label);
            connect(action, &QAction::triggered, this, [this,offset] {
                const int target = pagesLayout->indexOf(activePaper) + offset;
                if (target >= 0 && target < notebook.pages.size()) activatePage(notebook.pages.at(target).id);
            });
            return action;
        };
        previousPage = pageAction("上一页", -1);
        nextPage = pageAction("下一页", 1);
        dragPaper = documentMenu->addAction("拖动纸面");
        dragPaper->setCheckable(true);
        group->addAction(dragPaper);
        connect(dragPaper, &QAction::toggled, this, [this](bool enabled) {
            panning = false;
            for (auto *widget : pagesContainer->findChildren<QWidget *>())
                if (auto *page = dynamic_cast<Paper *>(widget))
                    page->setCursor(enabled ? Qt::OpenHandCursor : Qt::CrossCursor);
            refresh();
        });
        documentMenu->addSeparator();
        QAction *newDocument=documentMenu->addAction("新建笔记");
        QAction *importPdf=documentMenu->addAction("导入 PDF 讲义…");
        QAction *newPage=documentMenu->addAction("添加下一页");
        QAction *insertPage=documentMenu->addAction("在当前页后插入空白页");
        QAction *save=documentMenu->addAction("保存笔记…");
        QAction *exportPdfAction=documentMenu->addAction("导出批注 PDF…");
        exportPdfAction->setObjectName("exportPdf");
        QAction *open=documentMenu->addAction("打开笔记…");
        auto *viewMenu=menuBar()->addMenu("视图");
        QAction *fitAction=viewMenu->addAction("适合页面"); fitAction->setShortcut(QKeySequence("Ctrl+0")); fitAction->setObjectName("fitPage");
        connect(fitAction,&QAction::triggered,this,&Desk::fitPages);
        QAction *paperSettings=documentMenu->addAction("纸张设置…"); paperSettings->setObjectName("paperSettings");
        connect(paperSettings,&QAction::triggered,this,[this]{
            NotebookPage page; page.id=pageId; page.millimeters=activePaper->pageMillimeters; page.paper=activePaper->paperStyle;
            page.sourcePdfPage=activePaper->property("sourcePdfPage").toInt();
            page.gridSpacing=activePaper->gridSpacing; page.ruledSpacing=activePaper->ruledSpacing;
            page.ruledWidth=activePaper->ruledWidth; page.ruledLength=activePaper->ruledLength;
            PaperDialog dialog(page,this);
            if(dialog.exec()!=QDialog::Accepted) return;
            const auto configured=dialog.configuredPage();
            activePaper->pageMillimeters=configured.millimeters; activePaper->paperStyle=configured.paper;
            activePaper->gridSpacing=configured.gridSpacing; activePaper->ruledSpacing=configured.ruledSpacing;
            activePaper->ruledWidth=configured.ruledWidth; activePaper->ruledLength=configured.ruledLength;
            scheduleCheckpoint();
            updatePageGeometry(); activePaper->update(); capturePage();
        });
        connect(newDocument,&QAction::triggered,this,[this]{newNotebook();});
        connect(importPdf,&QAction::triggered,this,[this]{importPdfNotebook();});
        connect(newPage,&QAction::triggered,this,[this]{addNotebookPage();});
        connect(insertPage,&QAction::triggered,this,[this]{insertNotebookPageAfterActive();});
        connect(save,&QAction::triggered,this,[this]{saveNotebook();});
        connect(exportPdfAction,&QAction::triggered,this,[this]{exportPdf();});
        connect(open,&QAction::triggered,this,[this]{openNotebook();});
        auto documentButton=new QToolButton; documentButton->setText("笔记"); documentButton->setMenu(documentMenu); documentButton->setPopupMode(QToolButton::InstantPopup); head->addWidget(documentButton);
        auto *showMenu=toolsMenu->addAction("打开笔记菜单");
        registerShortcut(showMenu,"notebookMenu","F4");
        addAction(showMenu);
        connect(showMenu,&QAction::triggered,this,[this,documentButton]{
            if (!documentMenu->isVisible())
                documentMenu->popup(documentButton->mapToGlobal(QPoint(0, documentButton->height())));
        });
        auto bindDocumentAction=[&](QAction *action, QString id, QString key){
            registerShortcut(action,id,key);
            addAction(action);
        };
        bindDocumentAction(previousPage,"previousPage","PgUp");
        bindDocumentAction(nextPage,"nextPage","PgDown");
        bindDocumentAction(dragPaper,"dragPaper","");
        bindDocumentAction(newDocument,"newNotebook","Ctrl+N");
        bindDocumentAction(open,"openNotebook","Ctrl+O");
        bindDocumentAction(save,"saveNotebook","Ctrl+S");
        bindDocumentAction(importPdf,"importPdf","Ctrl+Shift+I");
        bindDocumentAction(exportPdfAction,"exportPdf","Ctrl+Shift+E");
        bindDocumentAction(newPage,"appendPage","Ctrl+Return");
        bindDocumentAction(insertPage,"insertPage","Ctrl+Shift+Return");
        bindDocumentAction(paperSettings,"paperSettings","");
        auto *folder=toolsMenu->addAction("默认文件夹…");
        connect(folder,&QAction::triggered,this,&Desk::chooseDocumentDirectory);
        documentMenu->addSeparator();
        documentMenu->addAction(shortcutSettingsAction);
        documentMenu->addAction(folder);
        auto *backendAction=toolsMenu->addAction("后端地址…");
        backendAction->setObjectName("configureBackend");
        documentMenu->addAction(backendAction);
        connect(backendAction,&QAction::triggered,this,&Desk::configureBackend);
        auto *providerAction=toolsMenu->addAction("模型与供应商…");
        providerAction->setObjectName("configureProviders");
        documentMenu->addAction(providerAction);
        connect(providerAction,&QAction::triggered,this,&Desk::configureProviders);
        setupTrial(documentMenu);
        auto *anchors = toolsMenu->addMenu("本页批注");
        connect(anchors, &QMenu::aboutToShow, this, [this,anchors]{
            anchors->clear();
            for (const auto &a : std::as_const(notebook.annotations)) {
                if (a.pageId != pageId) continue;
                auto *action = anchors->addAction(QString("批注 %1 · %2").arg(anchors->actions().size()+1)
                    .arg(a.stale ? "基于旧笔迹" : a.retryPending ? "待重试" : a.status=="understood" ? "✓" : "?"));
                connect(action,&QAction::triggered,this,[this,id=a.anchorId]{
                    discussion->hide(); visibleAnchors[pageId]=id; restoreAnchor();
                });
            }
        });
        head->addWidget(toolStatus); column->addLayout(head);
        column->addWidget(brushes);
        auto body=new QHBoxLayout; body->setSpacing(12); column->addLayout(body,1);
        pagesContainer->installEventFilter(this); pagesContainer->setObjectName("notebookPages"); pagesLayout=new QVBoxLayout(pagesContainer); pagesLayout->setContentsMargins(16,12,16,12); pagesLayout->setSpacing(16);
        paper->setDisplaySize({900,760}); pagesLayout->addWidget(paper);
        pagesView->setWidget(pagesContainer); pagesView->setWidgetResizable(false); pagesView->setAlignment(Qt::AlignHCenter|Qt::AlignTop); pagesView->setObjectName("pagesScrollArea"); body->addWidget(pagesView,1);
        connect(pagesView->verticalScrollBar(), &QScrollBar::valueChanged, this, &Desk::followViewportPage);
        pagesView->installEventFilter(this); pagesView->viewport()->installEventFilter(this); pagesView->viewport()->setFocusPolicy(Qt::StrongFocus);
        pagesView->viewport()->setAttribute(Qt::WA_AcceptTouchEvents, false);
        pagesView->viewport()->setCursor(Qt::OpenHandCursor); pagesView->viewport()->setMouseTracking(true);
        status->setToolTip("Agent 会话 PID  "+QString::number(QCoreApplication::applicationPid()));
        auto *navigation = new QHBoxLayout;
        for (auto *action : {previousPage, nextPage}) {
            auto *button = new QToolButton;
            button->setDefaultAction(action);
            button->setToolButtonStyle(Qt::ToolButtonTextOnly);
            button->setFocusPolicy(Qt::NoFocus);
            navigation->addWidget(button);
        }
        status->setObjectName("status");
        navigation->addWidget(status, 1);
        delivery->setObjectName("tutorNotice");
        navigation->addWidget(delivery);
        deliveryTimer.setSingleShot(true);
        connect(&deliveryTimer,&QTimer::timeout,delivery,&QLabel::clear);
        recording->setObjectName("trialIndicator");
        recording->setStyleSheet("color:#b13524;font-weight:bold");
        recording->hide();
        navigation->addWidget(recording);
        exportTrialBtn->setObjectName("exportTrialButton");
        exportTrialBtn->setFocusPolicy(Qt::NoFocus);
        exportTrialBtn->hide();
        navigation->addWidget(exportTrialBtn);
        column->addLayout(navigation);
        auto buildInfo = new QLabel(QString::fromStdString(BuildMetadata::current().displayText()));
        buildInfo->setObjectName("buildInfo");
        buildInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(buildInfo);

        note->setObjectName("note");
        auto *outer=new QVBoxLayout(note);
        outer->setContentsMargins(4,4,4,4); outer->setSpacing(2);
        marker->setObjectName("anchorMarker");
        outer->addWidget(marker); outer->addWidget(card);
        auto *margin=new QVBoxLayout(card);
        margin->setContentsMargins(5,4,5,4); margin->setSpacing(5);
        transcript->setObjectName("transcript");
        transcript->setTextFormat(Qt::PlainText);
        transcript->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        margin->addWidget(transcript);
        margin->addWidget(correct);
        hint->setTextFormat(Qt::PlainText); hint->setWordWrap(true);
        hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        margin->addWidget(hint);
        auto *refs=new QHBoxLayout(sources);
        refs->setContentsMargins(0,0,0,0);
        refs->setSpacing(2);
        refs->addWidget(new QLabel("讲义出处"));
        for (int i=0;i<3;++i) {
            auto *link=new QPushButton;
            link->setObjectName("lectureRef");
            links.append(link); refs->addWidget(link);
            connect(link,&QPushButton::clicked,this,[this,link]{
                const int source=link->property("pdfPage").toInt();
                for (const auto &page : std::as_const(notebook.pages)) {
                    if (page.sourcePdfPage!=source) continue;
                    const auto target=page.id;
                    if (target==pageId) scrollPageIntoView(activePaper);
                    else activatePage(target);
                    notice(QString("讲义第 %1 页").arg(source+1));
                    return;
                }
                notice("本笔记中没有该讲义页");
            });
        }
        margin->addWidget(sources);
        connect(marker,&QPushButton::clicked,this,[this]{
            if (auto *a=currentAnchor()) {
                if (a->status=="understood") expandedCheck=card->isVisible() ? QString() : a->anchorId;
                else foldedQuestion=card->isVisible() ? a->anchorId : QString();
                displayAnchor(*a);
            }
        });
        tutor.pairingChanged=[this](QString id,QString message){
            if (auto *a=currentAnchor(); a && a->anchorId==id) { updatePairing(*a); positionNote(); }
            notice(message);
        };
        tutor.ensurePageRendered = [this](Paper &canvas) {
            const int src = canvas.property("sourcePdfPage").toInt();
            if (src < 0 || !canvas.sourcePagePng.isEmpty() || !pdfSession || !pdfSession->isOpen()) return;
            const QByteArray png = pdfSession->renderPageSync(src);
            if (!png.isEmpty()) canvas.sourcePagePng = png;
        };
        tutor.changed = [this](const Annotation &a){
            scheduleCheckpoint();
            if (a.pageId == pageId && visibleAnchors.value(pageId) == a.anchorId) displayAnchor(a);
            else if (!tutor.busy(a)) {
                for (int i=0;i<notebook.pages.size();++i)
                    if (notebook.pages.at(i).id == a.pageId)
                        notice(QString("第 %1 页 · %2").arg(i+1).arg(a.retryPending ? "待重试" : "墨伴已回复"));
            }
        };
        hint->setObjectName("tutorHint");
        retry->setObjectName("retryTutor");
        correct->setObjectName("correctTutor");
        understood->setObjectName("markUnderstood");
        understood->setCheckable(true);
        margin->addWidget(retry);
        connect(retry,&QPushButton::clicked,this,[this]{
            auto *a = currentAnchor();
            if (!a) return;
            const bool review = a->stale;
            if (review) {
                if (!TutorScheduler::retarget(*a,activePaper->strokes)) {
                    notice("请先在原位置改写笔迹");
                    return;
                }
                activePaper->selection = a->strokeIds;
                activePaper->update();
                discussion->hide();
            }
            tutor.request(*a,*activePaper,context->snapshot(), review || !a->retryQuestion ? QString{} : a->draft.trimmed());
        });
        connect(correct,&QPushButton::clicked,this,[this]{
            const auto *selected = currentAnchor();
            if (!selected) return;
            const auto id = selected->anchorId;
            bool ok = false;
            const auto text = QInputDialog::getText(this,"纠正误读","正确的转写",QLineEdit::Normal,
                                     transcript->property("fullText").toString(),&ok).trimmed();
            auto *a = currentAnchor();
            if (!ok || text.isEmpty() || !a || a->anchorId != id || a->stale) return;
            a->correctedText = text;
            a->status = "open";
            expandedCheck.clear();
            trial.observe(TrialLog::Correction);
            tutor.request(*a,*activePaper,context->snapshot());
        });
        connect(understood,&QPushButton::clicked,this,[this](bool checked){
            if (auto *a = currentAnchor()) {
                a->status = checked ? "understood" : "open";
                expandedCheck.clear(); foldedQuestion.clear();
                if (checked) trial.observe(TrialLog::Understood);
                displayAnchor(*a);
                scheduleCheckpoint();
            }
        });
        auto ask=new QPushButton("问墨伴"); ask->setObjectName("ask");
        auto *actions=new QHBoxLayout;
        actions->addWidget(ask); actions->addWidget(understood);
        margin->addLayout(actions);
        code->setObjectName("pairCode");
        code->setAlignment(Qt::AlignCenter);
        code->setStyleSheet("font-weight:bold; letter-spacing:2px");
        code->setTextInteractionFlags(Qt::TextSelectableByMouse);
        margin->addWidget(code);
        auto *handoff=new QHBoxLayout;
        pairButton->setObjectName("pairAnchor"); syncButton->setObjectName("syncAnchor");
        handoff->addWidget(pairButton); handoff->addWidget(syncButton);
        margin->addLayout(handoff);
        connect(pairButton,&QPushButton::clicked,this,[this]{
            if (auto *a=currentAnchor()) tutor.pair(*a,*activePaper,context->snapshot());
        });
        connect(syncButton,&QPushButton::clicked,this,[this]{
            if (auto *a=currentAnchor()) tutor.sync(*a);
        });
        connect(ask,&QPushButton::clicked,this,[this]{showThread();}); note->hide();

        discussion->setObjectName("thread"); discussion->setFixedWidth(255); body->addWidget(discussion);
        auto chat=new QVBoxLayout(discussion); auto chatHead=new QHBoxLayout;
        chatHead->addWidget(new QLabel("选区讨论")); chatHead->addStretch();
        auto close=new QPushButton("收起"); chatHead->addWidget(close); chat->addLayout(chatHead);
        connect(close,&QPushButton::clicked,discussion,&QWidget::hide);
        chat->addWidget(crop); history->setReadOnly(true); chat->addWidget(history,1);
        question->setPlaceholderText("对这处笔迹追问…"); chat->addWidget(question);
        chat->addWidget(send);
        connect(question,&QLineEdit::textEdited,this,[this](const QString &text){
            if (auto *a=currentAnchor()) {
                a->draft=text;
                if (a->retryQuestion && !tutor.busy(*a)) {
                    a->retryPending = a->retryQuestion = false;
                    displayAnchor(*a);
                }
                scheduleCheckpoint();
            }
        });
        auto submit=[this]{
            auto *a=currentAnchor();
            const auto text=question->text().trimmed();
            if (!a || a->stale || text.isEmpty() || tutor.busy(*a)) return;
            tutor.request(*a,*activePaper,context->snapshot(),text);
        };
        connect(send,&QPushButton::clicked,this,submit); connect(question,&QLineEdit::returnPressed,this,submit);
        discussion->hide();
        paper->setProperty("pageId",pageId);
        paper->setProperty("sourcePdfPage",-1);
        paper->changed=[this]{capturePage(); if(activePaper==paper) refresh();};
        paper->inkChanged=[this]{refreshStaleAnchors(paper); scheduleCheckpoint(); context->inkChanged();};
        context->statusChanged=[this]{refresh();};
        paper->selected=[this]{ selectionChanged(paper); };
        paper->installEventFilter(this);
        paper->setFocusPolicy(Qt::StrongFocus);
        pagesView->setFocusPolicy(Qt::StrongFocus);
        pagesView->viewport()->installEventFilter(this);
        updatePageGeometry();
        recoveryFile = recovery.checkpointPath(notebook.id, sessionId);
        recoveryLock = recovery.acquire(recoveryFile);
        recoveryTimer.setSingleShot(true); recoveryTimer.setInterval(700);
        connect(&recoveryTimer, &QTimer::timeout, this, &Desk::checkpointNotebook);
        QTimer::singleShot(0, this, &Desk::offerRecovery);
        refresh();
    }
};

static int verifyOfflineOcr(QApplication &app, Desk &desk) {
    Paper *paper=nullptr;
    for(auto *widget:desk.findChildren<QWidget*>()) if((paper=dynamic_cast<Paper*>(widget))) break;
    QJsonObject evidence{{"mode","installed-app-offline-ocr"},{"input","mouse"},{"window","normal"}};
    auto finish=[&](bool ok,const QString &message,const QString &text=QString()) {
        evidence.insert("ok",ok); evidence.insert("message",message);
        evidence.insert("transcription",text);
        const auto metadata=BuildMetadata::current();
        evidence.insert("version",QString::fromStdString(metadata.version));
        evidence.insert("commit",QString::fromStdString(metadata.commit));
        std::puts(QJsonDocument(evidence).toJson(QJsonDocument::Compact).constData());
        return ok ? 0 : 1;
    };
    if(!paper) return finish(false,"writing canvas not found");
    bool scratchStarted=false;
    for(auto *action:desk.findChildren<QAction*>()) if(action->text()=="新建笔记") {
        action->trigger(); scratchStarted=true; break;
    }
    if(!scratchStarted) return finish(false,"scratch notebook action not found");
    if(!paper->strokes.isEmpty()) return finish(false,"scratch notebook did not open blank");
    if(paper->pageMillimeters!=QSizeF(297,210) || paper->paperStyle!="blank" || paper->gridSpacing!=8 ||
       paper->ruledSpacing!=8 || paper->ruledWidth!=.3 || paper->ruledLength!=FullPaperWidth)
        return finish(false,"scratch notebook paper settings do not match the offline fixture");
    desk.findChild<QAction*>("fitPage")->trigger();
    app.processEvents();
    evidence.insert("scratchNotebook",true);
    QLocalSocket subscription;
    subscription.connectToServer("inkmate-context-"+QString::number(QCoreApplication::applicationPid()),QIODevice::ReadOnly);
    if(!subscription.waitForConnected(3000)) return finish(false,"local context IPC connection failed");
    QJsonObject latest;
    auto read=[&]{
        app.processEvents();
        while(subscription.canReadLine()) latest=QJsonDocument::fromJson(subscription.readLine()).object();
    };
    auto point=[&](QPointF n){const auto r=paper->inkArea();return QPointF(r.left()+n.x()*r.width(),r.top()+n.y()*r.height());};
    const auto sample=offlineEquationSample();
    auto mouse=[&](QEvent::Type type,QPointF normalized,Qt::MouseButton button,Qt::MouseButtons buttons){
        const auto at=point(normalized);
        QMouseEvent event(type,at,paper->mapToGlobal(at.toPoint()),button,buttons,Qt::NoModifier);
        QApplication::sendEvent(paper,&event);
    };
    for(qsizetype i=0;i<sample.size()-1;++i) {
        const auto &path=sample[i];
        mouse(QEvent::MouseButtonPress,path.first(),Qt::LeftButton,Qt::LeftButton);
        for(qsizetype p=1;p<path.size();++p) {
            mouse(QEvent::MouseMove,path[p],Qt::NoButton,Qt::LeftButton);
            read(); QThread::msleep(25);
        }
        mouse(QEvent::MouseButtonRelease,path.last(),Qt::LeftButton,Qt::NoButton);
    }
    const auto &lastPath=sample.last();
    mouse(QEvent::MouseButtonPress,lastPath.first(),Qt::LeftButton,Qt::LeftButton);
    for(qsizetype p=1;p<lastPath.size();++p) {
        mouse(QEvent::MouseMove,lastPath[p],Qt::NoButton,Qt::LeftButton);
        read(); QThread::msleep(35);
    }
    const int finalStrokeId=paper->activeStrokeId();
    auto release=[&]{mouse(QEvent::MouseButtonRelease,lastPath.last(),Qt::LeftButton,Qt::NoButton);};
    QString transcript;
    QElapsedTimer wait; wait.start();
    while(wait.elapsed()<30000) {
        read();
        const auto ocr=latest.value("ocr").toObject();
        if(ocr.value("status").toString()=="error") {
            release();
            return finish(false,ocr.value("error").toString());
        }
        const auto snapshot=latest;
        const auto lines=ocr.value("lines").toArray();
        for(const auto &row:lines) {
            const auto line=row.toObject();
            bool containsFinalStroke=false;
            for(const auto &id:line.value("strokeIds").toArray()) if(id.toInt()==finalStrokeId) containsFinalStroke=true;
            const auto candidate=line.value("text").toString().trimmed();
            if(!candidate.isEmpty() && containsFinalStroke &&
               snapshot.value("activeStrokeId").toInt()==finalStrokeId &&
               ocr.value("status").toString()=="current" &&
               ocr.value("revision").toInt()==snapshot.value("revision").toInt()) transcript=candidate;
        }
        if(!transcript.isEmpty()) break;
        QThread::msleep(10);
    }
    if(transcript.isEmpty()) {
        release();
        return finish(false,"no nonempty OCR transcription arrived during writing");
    }
    evidence.insert("activeStrokeObserved",true);
    evidence.insert("strokeId",finalStrokeId);
    evidence.insert("ocrRevision",latest.value("ocr").toObject().value("revision"));
    evidence.insert("canvasRevision",latest.value("revision"));
    release();
    return finish(true,"local OCR updated during an unfinished stroke",transcript);
}

static int verifyClassroomNotebook(QApplication &app, Desk &desk, const QString &root) {
    QJsonObject evidence{{"mode","installed-app-independent-notebook"},{"input","simulated-mouse"},{"window","normal"}};
    const bool bundledRuntime=bundledOcrRuntimeAvailable();
    evidence.insert("ocrRuntime",bundledRuntime?"bundled":"development-fallback");
    auto finish=[&](bool ok,const QString &message) {
        evidence.insert("ok",ok); evidence.insert("message",message);
        const auto metadata=BuildMetadata::current();
        evidence.insert("version",QString::fromStdString(metadata.version));
        evidence.insert("commit",QString::fromStdString(metadata.commit));
        std::puts(QJsonDocument(evidence).toJson(QJsonDocument::Compact).constData());
        return ok ? 0 : 1;
    };
    auto boundedOcrEvidence=[&](const QJsonObject &snapshot) {
        const auto ocr=snapshot.value("ocr").toObject();
        QJsonArray strokeIds;
        for(const auto &stroke:snapshot.value("strokes").toArray()) {
            if(strokeIds.size()>=16) break;
            strokeIds.append(stroke.toObject().value("id"));
        }
        evidence.insert("ocrStatus",ocr.value("status"));
        evidence.insert("ocrRevision",ocr.value("revision"));
        evidence.insert("canvasRevision",snapshot.value("revision"));
        evidence.insert("ocrError",ocr.value("error").toString().left(240));
        evidence.insert("ocrStrokeIds",strokeIds);
        evidence.insert("ocrLineCount",qMin(ocr.value("lines").toArray().size(),16));
        QStringList lineSummaries;
        for(const auto &row:ocr.value("lines").toArray()) {
            if(lineSummaries.size()>=8) break;
            const auto line=row.toObject();
            QStringList ids;
            for(const auto &id:line.value("strokeIds").toArray()) {
                if(ids.size()>=16) break;
                ids.append(QString::number(id.toInt()));
            }
            lineSummaries.append(QString("%1:%2").arg(ids.join(","),line.value("text").toString().left(80)));
        }
        evidence.insert("ocrLines",lineSummaries.join(" | "));
    };
    auto action=[&](const QString &name)->QAction* {
        for(auto *candidate:desk.findChildren<QAction*>()) if(candidate->text()==name) return candidate;
        return nullptr;
    };
    if(qEnvironmentVariableIsSet("INKMATE_REQUIRE_BUNDLED_OCR") && !bundledRuntime)
        return finish(false,"installed app does not contain its OCR runtime");
    QList<Paper*> pages;
    for(auto *widget:desk.findChildren<QWidget*>()) if(auto *page=dynamic_cast<Paper*>(widget)) pages.append(page);
    if(pages.isEmpty()) return finish(false,"writing canvas not found");
    auto *first=pages.first();
    auto subscribe=[&](){
        auto *socket=new QLocalSocket(&desk);
        socket->connectToServer("inkmate-context-"+QString::number(QCoreApplication::applicationPid()),QIODevice::ReadOnly);
        return socket;
    };
    if(auto *fresh=action("新建笔记")) fresh->trigger(); else return finish(false,"new notebook action not found");
    app.processEvents();
    if(first->pageMillimeters!=QSizeF(297,210) || first->paperStyle!="blank" || !first->strokes.isEmpty())
        return finish(false,"new notebook did not start with the isolated A4 landscape blank page");
    if(auto *fit=desk.findChild<QAction*>("fitPage")) fit->trigger();
    auto draw=[&](Paper *page,const QList<QPointF> &points){
        const auto area=page->inkArea();
        auto at=[&](QPointF n){return QPointF(area.left()+n.x()*area.width(),area.top()+n.y()*area.height());};
        auto send=[&](QEvent::Type type,QPointF n,Qt::MouseButton button,Qt::MouseButtons buttons){
            const auto p=at(n); QMouseEvent event(type,p,page->mapToGlobal(p.toPoint()),button,buttons,Qt::NoModifier);
            QApplication::sendEvent(page,&event);
        };
        send(QEvent::MouseButtonPress,points.first(),Qt::LeftButton,Qt::LeftButton);
        for(qsizetype i=1;i<points.size();++i) send(QEvent::MouseMove,points[i],Qt::NoButton,Qt::LeftButton);
        send(QEvent::MouseButtonRelease,points.last(),Qt::LeftButton,Qt::NoButton); app.processEvents();
    };
    auto *subscriber=subscribe();
    if(!subscriber->waitForConnected(3000)) return finish(false,"local context subscription failed");
    if(auto *next=action("添加下一页")) next->trigger(); else return finish(false,"add page action not found");
    app.processEvents();
    pages.clear(); for(auto *widget:desk.findChildren<QWidget*>()) if(auto *page=dynamic_cast<Paper*>(widget)) pages.append(page);
    if(pages.size()!=2 || pages.first()->pageMillimeters!=QSizeF(297,210) || pages.last()->pageMillimeters!=QSizeF(297,210))
        return finish(false,"new independent notebook did not create two A4 landscape pages");
    auto *second=pages.last(); second->setFocus(); app.processEvents();
    const QString firstPageId=first->property("pageId").toString();
    const QString secondPageId=second->property("pageId").toString();
    auto idsFor=[](const Paper *page) {
        QList<int> ids; for(const auto &stroke:page->strokes) ids.append(stroke.id); return ids;
    };
    auto *pen=action("钢笔"); auto *marker=action("荧光笔");
    if(!pen || !marker) return finish(false,"public brush actions are missing");
    pen->trigger();
    for(const auto &stroke:offlineEquationSample()) draw(first,stroke);
    marker->trigger(); draw(second,{{.15,.32},{.21,.32}});
    if(first->strokes.size()!=6 || second->strokes.size()!=1 || first->strokes.first().tool!=Tool::Pen ||
       second->strokes.first().tool!=Tool::Marker ||
       first->strokes.first().brush.color==second->strokes.first().brush.color)
        return finish(false,"switching the public brush action did not create distinct page ink");
    if(auto *undo=action("撤销")) undo->trigger(); else return finish(false,"undo action not found");
    if(!second->strokes.isEmpty() || first->strokes.size()!=6 || second->canRedo()==false)
        return finish(false,"undo did not affect only the active page");
    if(auto *redo=action("重做")) redo->trigger(); else return finish(false,"redo action not found");
    if(second->strokes.size()!=1 || second->strokes.first().tool!=Tool::Marker || first->strokes.size()!=6)
        return finish(false,"redo did not restore only the active page");
    second->setFocus();
    auto *activeWindow=desk.windowHandle();
    if(activeWindow) activeWindow->requestActivate();
    QElapsedTimer activationWait; activationWait.start();
    while(!desk.isActiveWindow() && activationWait.elapsed()<3000) {
        app.processEvents(); QThread::msleep(10);
    }
    if(!activeWindow || !desk.isActiveWindow())
        return finish(false,"classroom verification window did not become active for the public shortcut");
    QKeyEvent penShortcut(QEvent::KeyPress,Qt::Key_P,Qt::NoModifier);
    QApplication::sendEvent(activeWindow,&penShortcut);
    QKeyEvent penRelease(QEvent::KeyRelease,Qt::Key_P,Qt::NoModifier);
    QApplication::sendEvent(activeWindow,&penRelease); app.processEvents();
    if(second->tool!=Tool::Pen) return finish(false,"pen keyboard shortcut did not select the pen");
    draw(second,{{.3,.42},{.34,.45},{.38,.42}});
    QAction *paperSettings=desk.findChild<QAction*>("paperSettings");
    if(!paperSettings) return finish(false,"paper settings action is missing");
    bool configured=false; QElapsedTimer paperDialogDeadline; paperDialogDeadline.start(); QTimer poll; poll.setInterval(10);
    QObject::connect(&poll,&QTimer::timeout,[&]{
        auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); if(!dialog || dialog->objectName()!="paperSettingsDialog") return;
        if(paperDialogDeadline.elapsed()>5000) { dialog->reject(); return; }
        auto *style=dialog->findChild<QComboBox*>("paperStyle"); auto *spacing=dialog->findChild<QDoubleSpinBox*>("gridSideMm");
        auto *apply=dialog->findChild<QPushButton*>("paperSettingsApply"); if(!style || !spacing || !apply) return;
        style->setCurrentIndex(style->findData("grid")); spacing->setValue(6.5); apply->click(); configured=true;
    });
    poll.start(); paperSettings->trigger(); poll.stop();
    if(!configured || second->paperStyle!="grid" || second->gridSpacing!=6.5 || first->paperStyle!="blank")
        return finish(false,"paper settings did not apply only to page two");
    const auto expectedFirstInk=first->readStrokes(idsFor(first));
    const auto expectedSecondInk=second->readStrokes(idsFor(second));
    const QString notebookPath=QDir(root).filePath("classroom.inkmate");
    auto fileAction=[&](const QString &label){
        bool selected=false; QElapsedTimer fileDialogDeadline; fileDialogDeadline.start(); QTimer dialogPoll; dialogPoll.setInterval(10);
        QObject::connect(&dialogPoll,&QTimer::timeout,[&]{
            auto *dialog=qobject_cast<QFileDialog*>(QApplication::activeModalWidget()); if(!dialog) return;
            if(fileDialogDeadline.elapsed()>8000) { static_cast<QDialog*>(dialog)->reject(); return; }
            const QString notebookName=QFileInfo(notebookPath).fileName();
            dialog->setDirectory(QFileInfo(notebookPath).absolutePath()); dialog->selectFile(notebookName);
            for(auto *edit:dialog->findChildren<QLineEdit*>()) edit->setText(notebookName);
            const auto files=dialog->selectedFiles();
            if(!files.isEmpty() && QFileInfo(files.first()).fileName()==notebookName) {
                selected=true; static_cast<QDialog*>(dialog)->accept();
            }
        });
        dialogPoll.start(); auto *entry=action(label); if(entry) entry->trigger(); dialogPoll.stop(); return selected;
    };
    if(!fileAction("保存笔记…") || !QFileInfo::exists(notebookPath)) return finish(false,"save through the public UI failed");
    QJsonObject beforeOpen; QFile saved(notebookPath);
    if(!saved.open(QIODevice::ReadOnly)) return finish(false,"saved notebook cannot be read");
    beforeOpen=QJsonDocument::fromJson(saved.readAll()).object(); saved.close();
    if(beforeOpen.value("pages").toArray().size()!=2) return finish(false,"saved notebook does not contain two pages");
    auto savedPageInk=[&](const QString &id) {
        for(const auto &page:beforeOpen.value("pages").toArray()) {
            const auto object=page.toObject(); if(object.value("id").toString()!=id) continue;
            QJsonArray strokes; for(const auto &stroke:object.value("strokes").toArray()) strokes.append(stroke);
            return strokes;
        }
        return QJsonArray{};
    };
    if(savedPageInk(firstPageId)!=expectedFirstInk || savedPageInk(secondPageId)!=expectedSecondInk)
        return finish(false,"saved notebook changed stroke identity or sample data");
    const bool opened=fileAction("打开笔记…");
    if(!opened) return finish(false,"open through the public UI did not select the saved notebook");
    pages.clear(); for(auto *widget:desk.findChildren<QWidget*>()) if(auto *page=dynamic_cast<Paper*>(widget)) pages.append(page);
    if(pages.size()!=2) return finish(false,"reopened notebook lost its second page");
    first=pages.first(); second=pages.last();
    const auto reopenedFirstInk=first->readStrokes(idsFor(first));
    const auto reopenedSecondInk=second->readStrokes(idsFor(second));
    if(first->property("pageId").toString()!=firstPageId || second->property("pageId").toString()!=secondPageId ||
       first->paperStyle!="blank" || second->paperStyle!="grid" || second->gridSpacing!=6.5 ||
       reopenedFirstInk!=expectedFirstInk || reopenedSecondInk!=expectedSecondInk ||
       second->strokes.size()!=2 || second->strokes[0].tool!=Tool::Marker || second->strokes[1].tool!=Tool::Pen)
        return finish(false,"reopen did not restore paper settings and per-stroke ink");
    auto sameInk=[](const QJsonArray &actual,const QJsonArray &expected) { return actual==expected; };
    delete subscriber;
    subscriber=subscribe();
    if(!subscriber->waitForConnected(3000)) return finish(false,"fresh local context subscription failed after reopening");
    QJsonObject latest; QElapsedTimer ocrWait; ocrWait.start();
    QSet<int> expectedIds;
    for(const auto &stroke:expectedFirstInk) expectedIds.insert(stroke.toObject().value("id").toInt());
    auto latestStrokeIds=[](const QJsonArray &strokes) {
        QSet<int> ids; for(const auto &stroke:strokes) ids.insert(stroke.toObject().value("id").toInt()); return ids;
    };
    while(ocrWait.elapsed()<30000) {
        app.processEvents(); while(subscriber->canReadLine()) latest=QJsonDocument::fromJson(subscriber->readLine()).object();
        const auto ocr=latest.value("ocr").toObject(); const auto lines=ocr.value("lines").toArray();
        const auto snapshotStrokes=latest.value("strokes").toArray();
        bool matchingPageInk=snapshotStrokes.size()==expectedFirstInk.size();
        matchingPageInk=matchingPageInk && latestStrokeIds(snapshotStrokes)==expectedIds;
        const auto acceptedLine=std::find_if(lines.cbegin(),lines.cend(),[&](const QJsonValue &row){
            const auto line=row.toObject(); const auto lineIds=line.value("strokeIds").toArray();
            if(lineIds.size()!=expectedIds.size()) return false;
            QSet<int> anchorIds; for(const auto &id:lineIds) anchorIds.insert(id.toInt());
            return anchorIds==expectedIds && !line.value("text").toString().trimmed().isEmpty();
        });
        const bool activeReopenedPage=latest.value("pageId").toString()==firstPageId && matchingPageInk;
        if(activeReopenedPage && ocr.value("revision").toInt()==latest.value("revision").toInt() &&
           ocr.value("status")=="current" && acceptedLine!=lines.cend()) {
            QStringList ids; QString transcript;
            for(const auto &stroke:expectedFirstInk) ids.append(QString::number(stroke.toObject().value("id").toInt()));
            transcript=acceptedLine->toObject().value("text").toString().trimmed();
            evidence.insert("ocrText",transcript);
            evidence.insert("ocrPageId",latest.value("pageId")); evidence.insert("ocrStrokeIds",ids.join(","));
            evidence.insert("activeReopenedPage",true); boundedOcrEvidence(latest); break;
        }
        if(ocr.value("status")=="error") { boundedOcrEvidence(latest); return finish(false,ocr.value("error").toString()); }
        QThread::msleep(10);
    }
    if(!evidence.contains("ocrText")) { boundedOcrEvidence(latest); return finish(false,"active page OCR did not converge after reopening"); }
    if(!sameInk(second->readStrokes(idsFor(second)),reopenedSecondInk) ||
       !sameInk(first->readStrokes(idsFor(first)),reopenedFirstInk))
        return finish(false,"reopen changed stroke identity or sample data");
    evidence.insert("pages",2); evidence.insert("reopened",true); evidence.insert("paperSettingsRestored",true);
    evidence.insert("inkRestored",true); evidence.insert("shortcut","P"); evidence.insert("settingsIsolated",true);
    evidence.insert("notebook",QFileInfo(notebookPath).fileName());
    return finish(true,"independent notebook classroom smoke passed");
}

int main(int argc,char **argv) {
    const bool verify=argc>=2 && QByteArray(argv[1])=="--verify-offline-ocr";
    const bool classroom=argc>=2 && QByteArray(argv[1])=="--verify-classroom-notebook";
    const bool verifyLecture=argc>=2 && QByteArray(argv[1])=="--verify-classroom-lecture";
    const bool smokeUi=argc>=2 && QByteArray(argv[1])=="--smoke-ui";
    if(verify || classroom || verifyLecture)
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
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
#ifndef Q_OS_MACOS
    app.setDesktopFileName("inkmate");
    const QIcon icon(":/inkmate/app-icon.png");
    if (!icon.isNull()) app.setWindowIcon(icon);
#endif
    app.setOrganizationName("InkMate");
    app.setApplicationName("墨伴");
    std::unique_ptr<QTemporaryDir> verificationRoot;
    if(verify || classroom || smokeUi) {
        verificationRoot=std::make_unique<QTemporaryDir>();
        if(!verificationRoot->isValid()) {
            QJsonObject error{{"mode",classroom?"installed-app-independent-notebook":verify?"installed-app-offline-ocr":"smoke-ui"},
                              {"ok",false},{"message","could not create isolated verification directory"}};
            std::puts(QJsonDocument(error).toJson(QJsonDocument::Compact).constData());
            return 1;
        }
        QDir().mkpath(verificationRoot->filePath("settings"));
        QDir().mkpath(verificationRoot->filePath("recovery"));
        QDir().mkpath(verificationRoot->filePath("cache"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,verificationRoot->filePath("settings"));
        qputenv("INKMATE_RECOVERY_DIR",verificationRoot->filePath("recovery").toLocal8Bit());
        qputenv("XDG_CACHE_HOME",verificationRoot->filePath("cache").toLocal8Bit());
    }
    if(verifyLecture) {
        if(argc<4) {
            std::puts("{\"mode\":\"installed-app-classroom-lecture\",\"ok\":false,\"message\":\"Usage: --verify-classroom-lecture INPUT.inkmate SCRATCH_DIRECTORY\"}");
            return 2;
        }
        const QString verificationScratch=QFileInfo(QString::fromLocal8Bit(argv[3])).absoluteFilePath();
        const QString settingsDirectory=QDir(verificationScratch).filePath("settings");
        QDir().mkpath(settingsDirectory);
        QDir().mkpath(QDir(verificationScratch).filePath("recovery"));
        QDir().mkpath(QDir(verificationScratch).filePath("cache"));
        qputenv("INKMATE_RECOVERY_DIR",QDir(verificationScratch).filePath("recovery").toLocal8Bit());
        qputenv("XDG_CACHE_HOME",QDir(verificationScratch).filePath("cache").toLocal8Bit());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settingsDirectory);
    }
    Desk desk; desk.show();
    if(verify) { app.processEvents(); return verifyOfflineOcr(app,desk); }
    if(classroom) { app.processEvents(); return verifyClassroomNotebook(app,desk,verificationRoot->path()); }
    if(verifyLecture) { app.processEvents(); return verifyClassroomLecture(app,desk,app.arguments()); }
    if(smokeUi) {
        app.processEvents();
        return 0;
    }
    if (qEnvironmentVariable("INKMATE_BACKEND_URL").trimmed().isEmpty() &&
        !QSettings().contains("tutor/backend")) {
        QSettings().setValue("tutor/backend", LocalBackendManager::defaultLocalUrl());
    }
    LocalBackendManager localBackend;
    localBackend.syncWithBackendUrl(TutorScheduler::backend());
    desk.backendUrlChanged = [&localBackend](const QString &url) {
        localBackend.syncWithBackendUrl(url);
    };
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &localBackend, [&localBackend] {
        localBackend.stop();
    });
    return app.exec();
}
