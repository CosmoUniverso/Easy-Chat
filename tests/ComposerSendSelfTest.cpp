#include "ui/ComposerSend.h"
#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <cstdlib>
#include <iostream>

static void check(bool result, const char *description) {
    if (!result) { std::cerr << description << '\n'; std::exit(1); }
}
static void key(QLineEdit &edit, int code, bool repeated = false) {
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier, QString{}, repeated);
    QApplication::sendEvent(&edit, &press);
    QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier, QString{}, repeated);
    QApplication::sendEvent(&edit, &release);
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QLineEdit edit;
    QPushButton send;
    int count = 0;
    new ec::ComposerSend(&edit, &send, [&] {
        if (edit.text().trimmed().isEmpty()) return;
        ++count;
        send.click(); // reentrant signal before text has cleared
        edit.clear();
    });
    edit.setText("hello");
    key(edit, Qt::Key_Return);
    check(count == 1 && edit.text().isEmpty(), "one submit and reentrant click suppressed");
    edit.setText("hello");
    key(edit, Qt::Key_Return, true);
    key(edit, Qt::Key_Enter, true);
    check(count == 1 && edit.text() == "hello", "held Enter must not send");
    key(edit, Qt::Key_Enter);
    check(count == 2, "intentional identical message must send");
    send.click();
    check(count == 2, "empty draft must not send");
    edit.setText("another");
    send.click();
    check(count == 3, "mouse must still send");
    return 0;
}
