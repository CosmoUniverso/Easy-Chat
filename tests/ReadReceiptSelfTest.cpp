#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "core/Protocol.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/TransportManager.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdlib>
#include <iostream>
using namespace ec;
static void check(bool b, const char *why) { if (!b) { std::cerr << why << '\n'; std::exit(1); } }
struct MemoryLink : Transport {
    QByteArray output;
    TransportType type() const override { return TransportType::Lan; }
    bool localAvailable() const override { return true; }
    bool peerReachable(const Peer &) const override { return true; }
    void start() override {}
    void stop() override {}
    bool sendFrame(const Peer &, const QByteArray &frame) override { output.append(frame); return true; }
    void receive(const QByteArray &bytes) { emit bytesReceived("tcp|peer", bytes); }
    QByteArray take() { QByteArray data; data.swap(output); return data; }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir; check(dir.isValid(), "temp directory");
    Database a(dir.path()+"/alice.db"), b(dir.path()+"/bob.db"); a.migrate(); b.migrate();
    CryptoEngine crypto;
    auto alice=crypto.createIdentity("alice"), bob=crypto.createIdentity("bob"), mallory=crypto.createIdentity("mallory");
    PeerManager ap(a), bp(b);
    auto hello=protocol::hello(bob, "12:34:56:78:9A:BC");
    check(protocol::verifyHello(hello) && protocol::verifyHelloExtension(hello), "both signatures valid");
    auto tampered=hello; tampered["extensionBluetoothAddress"]="12:34:56:78:9A:BD";
    check(protocol::verifyHello(tampered) && !protocol::verifyHelloExtension(tampered), "extension tamper rejected");
    auto legacy=hello; legacy.remove("extensionSignature"); legacy.remove("extensionBluetoothAddress");
    check(protocol::verifyHello(legacy) && !protocol::verifyHelloExtension(legacy), "v6 legacy compatibility");
    check(ap.updateFromHello("tcp|bob", TransportType::Lan, hello), "bob identity");
    check(ap.peer(bob.userId).bluetoothHintAddress == "12:34:56:78:9A:BC", "signed LAN address learned");
    check(ap.peer(bob.userId).bluetoothAddress.isEmpty(), "advertisement is not an authenticated RFCOMM link");
    check(a.peers().first().bluetoothHintAddress == "12:34:56:78:9A:BC", "hint persists separately");
    check(a.peers().first().connectivity.bluetoothCapable && !a.peers().first().connectivity.bluetoothReachable, "stored address enables attempts, not a live route");
    check(ap.updateFromHello("tcp|bob", TransportType::Lan, tampered), "base hello still valid");
    check(ap.peer(bob.userId).bluetoothHintAddress == "12:34:56:78:9A:BC", "invalid extension cannot replace address");
    check(ap.updateFromHello("tcp|bob", TransportType::Lan, hello), "refresh capability");
    check(bp.updateFromHello("tcp|alice", TransportType::Lan, protocol::hello(alice)), "alice identity");
    check(ap.updateFromHello("tcp|mallory", TransportType::Lan, protocol::hello(mallory)), "mallory identity");
    MemoryLink al,bl; TransportManager at,bt;
    check(at.addTransport(&al)&&bt.addTransport(&bl), "register links"); at.startAll();bt.startAll();
    ConversationManager ac(a,crypto,ap,at,alice),bc(b,crypto,bp,bt,bob);
    const auto id=ac.ensureDirectConversation(bob.userId);
    check(id==bc.ensureDirectConversation(alice.userId), "direct conversation");
    check(ac.sendMessage(id,"first",TransportPolicy::LanOnly), "send");
    const auto first=a.messages(id).first();
    bl.receive(al.take()); const auto ack=bl.take(); al.receive(ack);
    check(ac.deliveryIndicator(first.id)==QStringLiteral("✓✓") && !ac.allRecipientsRead(first.id), "delivery is not reading");
    check(b.unviewedMessageIds(id).contains(first.id), "receipt pending local view");
    QCoreApplication::processEvents();
    // Any identity announcements do not change the read state.
    al.receive(bl.take());
    check(!ac.allRecipientsRead(first.id), "mere reception not read");
    bc.markConversationViewed(id,TransportPolicy::LanOnly,true);
    QCoreApplication::processEvents();
    auto receipt=bl.take(); check(!receipt.isEmpty(), "view produces receipt");
    al.receive(receipt); check(ac.allRecipientsRead(first.id), "authenticated view marks read");
    bl.receive(al.take()); QCoreApplication::processEvents();
    check(b.unviewedMessageIds(id).isEmpty(), "view marker persisted");
    check(a.messages(id).size()==1 && b.messages(id).size()==1, "receipt not a chat message");
    al.receive(ack); al.receive(receipt);
    check(ac.allRecipientsRead(first.id), "late delivery ACK and replay cannot downgrade read");
    check(ac.sendMessage(id,"second",TransportPolicy::LanOnly), "send second");
    Message second; for (const auto &m : a.messages(id)) if (m.text == "second") second=m;
    check(!second.id.isEmpty(), "second message persisted");
    bl.receive(al.take()); al.receive(bl.take());
    Message forged; forged.id=protocol::readReceiptId(second.id,mallory.userId); forged.senderId=mallory.userId;
    forged.conversationId=id; forged.kind="read-receipt"; forged.targetMessageId=second.id;
    auto frame=protocol::encryptedMessage(crypto.encryptFor(forged,mallory,bp.peer(alice.userId)));
    frame["type"]="read-receipt"; al.receive(protocol::frame(frame));
    check(!ac.allRecipientsRead(second.id), "non-recipient cannot mark another recipient read");
    bc.markConversationViewed(id,TransportPolicy::LanOnly,false);
    QCoreApplication::processEvents(); al.receive(bl.take());
    check(!ac.allRecipientsRead(second.id), "privacy opt-out does not send receipt");
    check(b.unviewedMessageIds(id).isEmpty(), "local read state still cleared");
    at.stopAll();bt.stopAll();
    std::cout << "Signed HELLO extension, read/delivery separation, replay and privacy passed\n";
}
