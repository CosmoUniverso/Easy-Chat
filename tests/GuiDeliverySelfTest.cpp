#include "app/Appearance.h"
#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "core/Protocol.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/TransportManager.h"
#include "transport/bluetooth/BluetoothTransport.h"
#include "ui/MainWindow.h"
#include "ui/FullMainWindow.h"
#include <QApplication>
#include <QListWidget>
#include <QAbstractItemModel>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLineEdit>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <cstdlib>
#include <iostream>

using namespace ec;
static void check(bool result, const char *why) { if (!result) { std::cerr << why << '\n'; std::exit(1); } }
static void settle() { QEventLoop loop; QTimer::singleShot(100, &loop, &QEventLoop::quit); loop.exec(); }
struct MemoryLink : Transport {
    QByteArray output;
    TransportType type() const override { return TransportType::Lan; }
    bool localAvailable() const override { return true; }
    bool peerReachable(const Peer &) const override { return true; }
    void start() override {}
    void stop() override {}
    bool sendFrame(const Peer &, const QByteArray &frame) override { output.append(frame); return true; }
    void receive(const QString &host, const QByteArray &bytes) { emit bytesReceived(host, bytes); }
    QByteArray take() { QByteArray data; data.swap(output); return data; }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    applyGlobalDarkTheme(app);
    QTemporaryDir dir; check(dir.isValid(), "temporary database directory");
    Database a(dir.path()+"/alice.db"), b(dir.path()+"/bob.db"); a.migrate(); b.migrate();
    CryptoEngine crypto;
    const auto alice=crypto.createIdentity("alice"), bob=crypto.createIdentity("bob");
    PeerManager ap(a), bp(b);
    check(ap.updateFromHello("tcp|bob", TransportType::Lan, protocol::hello(bob)), "bob identity");
    check(bp.updateFromHello("tcp|alice", TransportType::Lan, protocol::hello(alice)), "alice identity");
    MemoryLink al,bl; TransportManager at,bt;
    check(at.addTransport(&al)&&bt.addTransport(&bl), "transport registration");
    at.startAll(); bt.startAll();
    ConversationManager ac(a,crypto,ap,at,alice), bc(b,crypto,bp,bt,bob);
    const auto id=ac.ensureDirectConversation(bob.userId);
    check(id==bc.ensureDirectConversation(alice.userId), "direct conversation");
    BluetoothTransport bluetooth;
    MainWindow light(bob,crypto,bp,bc,bt,bluetooth);
    FullMainWindow full(bob,crypto,bp,bc,bt,bluetooth);
    light.show(); light.activateConversation(id); light.hide();
    full.show(); full.activateConversation(id); settle();
    auto *history=full.findChild<QTextBrowser*>("fullMessages");
    auto *compact=light.findChild<QTextBrowser*>("messages");
    auto *edit=full.findChild<QLineEdit*>("fullMessageEdit");
    check(history && compact && edit, "real windows and composer available");
    edit->setText("outgoing-gui");
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(edit, &press);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(edit, &release);
    settle();
    check(b.messages(id).size()==1 && edit->text().isEmpty(), "real GUI send, saved once and cleared");
    check(history->toPlainText().contains("outgoing-gui"), "outgoing visible");
    al.receive("tcp|bob", bl.take()); bl.receive("tcp|alice", al.take());
    auto receive=[&](int count, const QString &prefix) {
        for (int i=0;i<count;++i)
            check(ac.sendMessage(id, prefix+QString::number(i), TransportPolicy::LanOnly), "remote send");
        bl.receive("tcp|alice", al.take());
        al.receive("tcp|bob", bl.take());
        settle();
    };
    receive(1,"single-");
    check(b.unviewedMessageIds(id).size()==1, "receipt is pending until actually viewed");
    light.confirmVisibleConversation(true); // Light is hidden; cannot emit a receipt.
    check(b.unviewedMessageIds(id).size()==1, "hidden window cannot mark viewed");
    check(history->toPlainText().contains("single-0"), "single incoming visible");
    std::cerr << "GUI: starting 100-message burst" << std::endl;
    receive(100,"burst-");
    std::cerr << "GUI: burst completed" << std::endl;
    check(b.messages(id).size()==102, "all 102 texts persisted");
    check(history->toPlainText().contains("burst-99"), "burst visible in Full");
    check(compact->toPlainText().contains("burst-99"), "burst visible in Light");
    auto *bar=history->verticalScrollBar();
    check(bar->maximum()>0 && bar->value()==bar->maximum(), "Full follows bottom after burst layout");
    bar->triggerAction(QAbstractSlider::SliderToMinimum); settle();
    check(bar->value()==bar->minimum(), "manual navigation to history");
    receive(1,"stay-up-");
    check(bar->value()==bar->minimum(), "incoming message preserves reading position");
    bar->triggerAction(QAbstractSlider::SliderToMaximum); settle();
    receive(1,"follow-");
    check(bar->value()==bar->maximum(), "return to bottom and keep following");
    int docChanges=0;
    const auto docConnection=QObject::connect(history->document(), &QTextDocument::contentsChanged, &full, [&] { ++docChanges; });
    auto *chatList=full.findChild<QListWidget*>("fullConversationList");
    check(chatList && chatList->count()==1, "chat list available");
    int rowChanges=0;
    auto countRows=[&](const QModelIndex &, int, int) { ++rowChanges; };
    const auto inserted=QObject::connect(chatList->model(), &QAbstractItemModel::rowsInserted, &full, countRows);
    const auto removed=QObject::connect(chatList->model(), &QAbstractItemModel::rowsRemoved, &full, countRows);
    // Peer identity and route refresh alone should not rebuild unchanged HTML.
    check(bp.updateFromHello("tcp|alice", TransportType::Lan, protocol::hello(alice)), "repeat known identity");
    settle();
    check(docChanges==0, "unchanged history not rebuilt");
    check(rowChanges==0, "unchanged chat list not rebuilt");
    QObject::disconnect(inserted); QObject::disconnect(removed);
    QObject::disconnect(docConnection);
    full.hide(); light.show(); light.activateConversation(id); settle();
    receive(1,"light-");
    check(compact->toPlainText().contains("light-0"), "Light receives after switching");
    check(compact->verticalScrollBar()->value()==compact->verticalScrollBar()->maximum(), "Light follows bottom");
    at.stopAll(); bt.stopAll();
    std::cout << "Real Light/Full widgets, send, 100-message burst, stable scroll, unchanged HTML and switching passed\n";
}
