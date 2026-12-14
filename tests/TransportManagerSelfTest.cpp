#include "transport/TransportManager.h"
#include <QCoreApplication>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace ec;
static void check(bool b, const char *why) { if (!b) { std::cerr << why << '\n'; std::abort(); } }
struct Fake : Transport {
    TransportType kind; bool available=true, reachable=true, accepts=true; int starts=0, stops=0, sends=0, scans=0, requests=0, cost=100;
    explicit Fake(TransportType t) : kind(t) {}
    TransportType type() const override { return kind; }
    bool localAvailable() const override { return available; }
    bool peerReachable(const Peer &) const override { return reachable; }
    void start() override { ++starts; }
    void stop() override { ++stops; }
    bool requestDiscovery() override { ++scans; return true; }
    void requestConnection(const Peer &) override { ++requests; }
    bool sendFrame(const Peer &, const QByteArray &) override { ++sends; return accepts; }
    int linkCost(const Peer &) const override { return cost; }
    void receive() { emit bytesReceived("peer", "bytes"); }
};
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv); TransportManager m;
    Fake bt(TransportType::Bluetooth),lan(TransportType::Lan),dup(TransportType::Bluetooth);
    auto *internet=new Fake(TransportType::Internet);
    Fake invalid(static_cast<TransportType>(99));
    check(!m.addTransport(nullptr) && !m.addTransport(&invalid),"invalid registration");
    check(m.addTransport(&bt)&&m.addTransport(&lan)&&m.addTransport(internet),"register");
    check(!m.addTransport(&dup)&&!m.addTransport(&bt),"reject duplicate");
    Peer p; p.connectivity.bluetoothCapable=true; p.connectivity.lanCapable=true; p.connectivity.internetCapable=true;
    int received=0; QObject::connect(&m,&TransportManager::bytesReceived,&app,[&](TransportType t,const QString &,const QByteArray &){check(t==TransportType::Bluetooth,"signal source");++received;});
    bt.receive(); check(received==0 && m.candidates(p,TransportPolicy::Auto).isEmpty(),"before start");
    check(!m.requestDiscovery(TransportType::Lan) && lan.scans==0,"discovery before start");
    m.startAll();m.startAll();check(bt.starts==1 && lan.starts==1 && internet->starts==1,"idempotent start");
    check(m.requestDiscovery(TransportType::Lan) && lan.scans==1 && bt.scans==0,"targeted discovery");
    lan.available=false; check(!m.requestDiscovery(TransportType::Lan) && lan.scans==1,"unavailable discovery"); lan.available=true;
    bt.receive();check(received==1,"forward once");
    lan.cost=10;bt.cost=30;internet->cost=160;
    check(m.candidates(p,TransportPolicy::Auto).first()==TransportType::Lan,"auto cost");
    p.connectivity.lanCapable=false;
    check(!m.routesFor(p).lan && m.candidates(p,TransportPolicy::LanOnly).isEmpty(),"remote intersection");
    p.connectivity.lanCapable=true;lan.available=false;
    check(!m.routesFor(p).lan,"local intersection");lan.available=true;
    lan.reachable=false;check(!m.routesFor(p).lan,"reachability");lan.reachable=true;
    check(m.candidates(p,TransportPolicy::PreferInternet).first()==TransportType::Internet,"prefer internet");
    lan.accepts=false;TransportType used=TransportType::Internet;
    check(m.send(p,"bytes",TransportPolicy::Auto,&used)&&used==TransportType::Bluetooth,"fallback");
    check(!m.send(p,"bytes",TransportPolicy::LanOnly),"strict only");
    // Auto must try a live Bluetooth link after LAN loss, and strict LAN must not dial BT.
    p.identityFingerprint="verified"; p.bluetoothAddress="11:22:33:44:55:66";
    lan.reachable=false;
    check(m.send(p,"bytes",TransportPolicy::Auto,&used)&&used==TransportType::Bluetooth,"auto after LAN loss");
    bt.reachable=false; internet->reachable=false;
    check(!m.send(p,"bytes",TransportPolicy::LanOnly)&&bt.requests==0,"LAN-only never dials Bluetooth");
    check(!m.send(p,"bytes",TransportPolicy::Auto)&&bt.requests==1,"Auto requests known Bluetooth without route");
    lan.reachable=true;lan.accepts=true;
    check(m.send(p,"bytes",TransportPolicy::PreferBluetooth,&used)&&used==TransportType::Lan&&bt.requests==2,"prefer Bluetooth reconnect with LAN fallback");
    p.identityFingerprint.clear();
    check(!m.send(p,"bytes",TransportPolicy::BluetoothOnly)&&bt.requests==2,"no reconnect for unverified peer");
    bt.reachable=true; internet->reachable=true;
    internet->cost=std::numeric_limits<int>::max();check(m.routeCost(p,TransportType::Internet)==999999,"bounded cost");
    delete internet;check(!m.routesFor(p).internet,"destroyed transport");
    m.stopAll();m.stopAll();bt.receive();check(received==1 && bt.stops==1 && !m.routesFor(p).bluetooth,"stop");
    check(!m.requestDiscovery(TransportType::Lan) && lan.scans==1,"stopped discovery");
    check(!m.addTransport(&dup),"sealed");m.startAll();check(bt.starts==2,"restart");m.stopAll();
}
