#pragma once

#include <QAbstractTextDocumentLayout>
#include <QKeyEvent>
#include <QScrollBar>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QWheelEvent>

namespace ec {
// Coalesce document replacement outside composer and network signal stacks.
// A later layout/range change must not leave the bottom-following view above
// its newest message. Explicit user navigation stops bottom following.
class ChatHistoryView final : public QTextBrowser {
public:
    explicit ChatHistoryView(QWidget *parent = nullptr) : QTextBrowser(parent) {
        auto *bar = verticalScrollBar();
        connect(bar, &QScrollBar::rangeChanged, this, [this](int, int) {
            if (following_) queueBottom();
        });
        connect(bar, &QScrollBar::actionTriggered, this, [this](int action) {
            if (action == QAbstractSlider::SliderToMaximum) following_ = true;
            else {
                following_ = false;
                QTimer::singleShot(0, this, [this] { following_ = nearBottom(); });
            }
        });
        connect(bar, &QScrollBar::sliderPressed, this, [this] { following_ = false; });
        connect(bar, &QScrollBar::sliderReleased, this, [this] { following_ = nearBottom(); });
    }

    void setHistory(const QString &key, const QString &html, bool forceBottom = false) {
        if (key != pendingKey_ || forceBottom) following_ = true;
        pendingKey_ = key;
        pendingHtml_ = html;
        if (renderPending_) return;
        if (renderedKey_ == key && renderedHtml_ == html) {
            if (following_) queueBottom();
            return;
        }
        renderPending_ = true;
        QTimer::singleShot(0, this, [this] {
            renderPending_ = false;
            if (renderedKey_ == pendingKey_ && renderedHtml_ == pendingHtml_) {
                if (following_) queueBottom();
                return;
            }
            const int oldPosition = verticalScrollBar()->value();
            renderedKey_ = pendingKey_;
            renderedHtml_ = pendingHtml_;
            setHtml(renderedHtml_);
            // Force layout before asking for the maximum; resize/late layouts
            // are handled by rangeChanged as well.
            document()->documentLayout()->documentSize();
            if (following_) queueBottom();
            else verticalScrollBar()->setValue(oldPosition);
        });
    }

    bool readyAtBottom(const QString &id) const { return !renderPending_ && !bottomPending_ && renderedKey_ == id && nearBottom(); }

    void followLatest() { following_ = true; queueBottom(); }
    void jumpToMessage(const QString &anchor) { following_ = false; scrollToAnchor(anchor); }

protected:
    void wheelEvent(QWheelEvent *event) override {
        following_ = false;
        QTextBrowser::wheelEvent(event);
        following_ = nearBottom();
    }
    void keyPressEvent(QKeyEvent *event) override {
        const int key = event->key();
        const bool navigation = key == Qt::Key_Up || key == Qt::Key_Down ||
            key == Qt::Key_PageUp || key == Qt::Key_PageDown || key == Qt::Key_Home || key == Qt::Key_End;
        if (navigation) following_ = false;
        QTextBrowser::keyPressEvent(event);
        if (navigation) following_ = nearBottom();
    }

private:
    bool nearBottom() const {
        auto *bar = verticalScrollBar();
        return bar->maximum() - bar->value() <= 4;
    }
    void queueBottom() {
        if (bottomPending_) return;
        bottomPending_ = true;
        QTimer::singleShot(0, this, [this] {
            bottomPending_ = false;
            if (following_) verticalScrollBar()->setValue(verticalScrollBar()->maximum());
        });
    }
    QString pendingKey_, pendingHtml_, renderedKey_, renderedHtml_;
    bool following_ = true, renderPending_ = false, bottomPending_ = false;
};
} // namespace ec
