#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "core/Protocol.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/TransportManager.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryDir>
#include <QSet>
#include <iostream>
#include <cstdlib>

using namespace ec;
static void check(bool b, const char *why) { if (!b) { std::cerr << why << '\n'; std::abort(); } }
struct MemoryLink : Transport {
    bool online = false;
    QByteArray output;
    TransportType type() const override { return TransportType::Lan; }
    bool localAvailable() const override { return true; }
    bool peerReachable(const Peer &) const override { return online; }
    void start() override {}
    void stop() override {}
    bool sendFrame(const Peer &, const QByteArray &frame) override {
        if (!online) return false;
        output.append(frame); return true;
    }
    void receive(const QString &host, const QByteArray &bytes) { emit bytesReceived(host, bytes); }
    QByteArray take() { QByteArray data; data.swap(output); return data; }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir; check(dir.isValid(), "temp directory");
    Database a(dir.path()+"/alice.db"), b(dir.path()+"/bob.db"); a.migrate(); b.migrate();
    CryptoEngine crypto;
    const auto alice=crypto.createIdentity("alice"), bob=crypto.createIdentity("bob");
    PeerManager ap(a), bp(b);
    check(ap.updateFromHello("tcp|bob",TransportType::Lan,protocol::hello(bob)),"signed bob hello");
    check(bp.updateFromHello("tcp|alice",TransportType::Lan,protocol::hello(alice)),"signed alice hello");
    MemoryLink al,bl; TransportManager at,bt;
    check(at.addTransport(&al)&&bt.addTransport(&bl),"add routes");
    at.startAll();bt.startAll();
    ConversationManager ac(a,crypto,ap,at,alice),bc(b,crypto,bp,bt,bob);
    const auto id=ac.ensureDirectConversation(bob.userId);
    check(id==bc.ensureDirectConversation(alice.userId),"same direct conversation");
    constexpr int count=100;
    for(int i=0;i<count;++i)
        check(ac.sendMessage(id,QStringLiteral("offline-%1").arg(i),TransportPolicy::LanOnly),"queue offline text");
    check(a.outboxCount()==count && b.messages(id).isEmpty(),"durable offline backlog");
    int received=0;
    QObject::connect(&bc,&ConversationManager::messageAdded,&app,[&](const Message &m){if(m.senderId==alice.userId)++received;});
    // Reconnection must wake backoff without another send or policy change.
    const auto now=QDateTime::currentMSecsSinceEpoch();
    for (const auto &entry : a.outboxEntries())
        a.updateOutboxRetry(entry.id, now+60000, 5);
    { QEventLoop offlineLoop; QTimer::singleShot(2500, &offlineLoop, &QEventLoop::quit); offlineLoop.exec(); }
    check(a.outboxCount()==count && al.output.isEmpty(), "backoff stays queued while offline");
    al.online=bl.online=true;
    QByteArray replay;
    // Deliver in two or more bounded retry batches, then replay the same ciphertexts.
    for(int round=0;round<4 && a.outboxCount()>0;++round) {
        QEventLoop loop; QTimer::singleShot(2500, &loop, &QEventLoop::quit); loop.exec();
        const auto batch=al.take(); check(!batch.isEmpty(),"queued messages sent after reconnect");
        replay+=batch;
        for(qsizetype offset=0;offset<batch.size();offset+=137)
            bl.receive("tcp|alice",batch.mid(offset,137));
        const auto acks=bl.take(); check(!acks.isEmpty(),"receiver emits signed ACKs");
        al.receive("tcp|bob",acks);
    }
    check(a.outboxCount()==0,"all messages ACKed");
    check(received==count && b.messages(id).size()==count,"all messages persisted exactly once");
    QSet<QString> texts; for(const auto &m:b.messages(id))texts.insert(m.text);
    check(texts.size()==count,"all distinct payloads");
    bl.receive("tcp|alice",replay);
    check(received==count && b.messages(id).size()==count,"replay idempotent");
    al.receive("tcp|bob",bl.take());
    check(a.outboxCount()==0,"duplicate ACKs safe");
    at.stopAll();bt.stopAll();
    std::cout << "100 offline messages, automatic reconnect wake, fragmented reception, signed ACKs and replay passed\n";
}
