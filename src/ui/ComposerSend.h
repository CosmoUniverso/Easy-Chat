#pragma once
#include <QObject>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <functional>
#include <utility>

namespace ec {
// Single submission path for keyboard and mouse. Ignore held Enter, not
// intentionally repeated text; nested signals cannot submit during a send.
class ComposerSend final : public QObject {
public:
    ComposerSend(QLineEdit *edit, QPushButton *button, std::function<void()> submit)
        : QObject(edit), submit_(std::move(submit)) {
        button->setAutoRepeat(false);
        button->setAutoDefault(false);
        button->setDefault(false);
        edit->installEventFilter(this);
        button->installEventFilter(this);
        connect(edit, &QLineEdit::returnPressed, this, [this] { invoke(); });
        connect(button, &QPushButton::clicked, this, [this] { invoke(); });
    }
protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease) {
            auto *key = static_cast<QKeyEvent *>(event);
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) && key->isAutoRepeat())
                return true;
        }
        return QObject::eventFilter(watched, event);
    }
private:
    void invoke() {
        if (busy_) return;
        const QScopedValueRollback<bool> guard(busy_, true);
        submit_();
    }
    bool busy_ = false;
    std::function<void()> submit_;
};
}
