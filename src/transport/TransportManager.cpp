#include "transport/TransportManager.h"

#include <algorithm>
#include <QtGlobal>
#include <QPair>

namespace ec {

TransportManager::TransportManager(QObject *parent) : QObject(parent) {}

bool TransportManager::addTransport(Transport *transport) {
    if (!transport || sealed_ || transport->thread() != thread()) return false;
    const auto type = transport->type();
    switch (type) {
    case TransportType::Bluetooth: case TransportType::Lan: case TransportType::Internet: break;
    default: return false;
    }
    const int key = static_cast<int>(type);
    if (transports_.contains(key)) return false;
    transports_.insert(key, QPointer<Transport>(transport));
    connect(transport, &Transport::bytesReceived, this,
            [this, type](const QString &key, const QByteArray &bytes) {
                if (running_) emit bytesReceived(type, key, bytes);
            });
    connect(transport, &Transport::statusMessage, this, &TransportManager::statusMessage);
    return true;
}

void TransportManager::setIdentity(const LocalIdentity &identity) {
    for (const auto &t : transports_) if (t) t->setIdentity(identity);
}

void TransportManager::startAll() {
    if (running_) return;
    sealed_ = true;
    running_ = true;
    for (const auto &t : transports_) if (t) t->start();
}
void TransportManager::stopAll() {
    if (!running_) return;
    running_ = false;
    for (const auto &t : transports_) if (t) t->stop();
}

bool TransportManager::requestDiscovery(TransportType type) {
    auto *t = transports_.value(static_cast<int>(type)).data();
    return running_ && t && t->localAvailable() && t->requestDiscovery();
}

bool TransportManager::routeAvailable(const Peer &peer, TransportType type) const {
    auto *t = transports_.value(static_cast<int>(type)).data();
    if (!running_ || !t || !t->localAvailable() || !t->peerReachable(peer)) return false;
    switch (type) {
    case TransportType::Bluetooth: return peer.connectivity.bluetoothCapable;
    case TransportType::Lan: return peer.connectivity.lanCapable;
    case TransportType::Internet: return peer.connectivity.internetCapable;
    }
    return false;
}

RouteState TransportManager::routesFor(const Peer &peer) const {
    RouteState r;
    r.bluetooth = routeAvailable(peer, TransportType::Bluetooth);
    r.lan = routeAvailable(peer, TransportType::Lan);
    r.internet = routeAvailable(peer, TransportType::Internet);
    return r;
}

int TransportManager::policyBias(TransportType type, TransportPolicy policy) const {
    switch (policy) {
    case TransportPolicy::PreferBluetooth: return type == TransportType::Bluetooth ? -500 : 0;
    case TransportPolicy::PreferLan: return type == TransportType::Lan ? -500 : 0;
    case TransportPolicy::PreferInternet: return type == TransportType::Internet ? -500 : 0;
    default: return 0;
    }
}

int TransportManager::routeCost(const Peer &peer, TransportType type, TransportPolicy policy) const {
    if (!routeAvailable(peer, type)) return 1000000;
    auto *t = transports_.value(static_cast<int>(type)).data();
    const qint64 cost = qint64(t->linkCost(peer)) + policyBias(type, policy);
    return int(qBound(qint64(0), cost, qint64(999999)));
}

QList<TransportType> TransportManager::candidates(const Peer &peer, TransportPolicy policy) const {
    QList<TransportType> allowed;
    switch (policy) {
    case TransportPolicy::BluetoothOnly: allowed = {TransportType::Bluetooth}; break;
    case TransportPolicy::LanOnly: allowed = {TransportType::Lan}; break;
    case TransportPolicy::InternetOnly: allowed = {TransportType::Internet}; break;
    default: allowed = {TransportType::Bluetooth, TransportType::Lan, TransportType::Internet}; break;
    }

    // Route state/RTT can change from a QUIC worker while sorting. Snapshot once.
    QList<QPair<TransportType, int>> scored;
    for (const auto type : allowed) {
        const int cost = routeCost(peer, type, policy);
        if (cost < 1000000) scored.append({type, cost});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto &a, const auto &b) {
        return a.second < b.second;
    });
    QList<TransportType> result;
    for (const auto &entry : scored) result.append(entry.first);
    return result;
}

QString TransportManager::bestRouteDescription(const Peer &peer, TransportPolicy policy, int *cost) const {
    const auto list = candidates(peer, policy);
    if (list.isEmpty()) {
        if (cost) *cost = -1;
        return {};
    }
    const auto type = list.first();
    if (cost) *cost = routeCost(peer, type, policy);
    auto *t = transports_.value(static_cast<int>(type)).data();
    return t ? t->linkDescription(peer) : transportName(type);
}

bool TransportManager::send(const Peer &peer, const QByteArray &bytes, TransportPolicy policy,
                            TransportType *used, QString *description) {
    const bool mayBluetooth = policy != TransportPolicy::LanOnly && policy != TransportPolicy::InternetOnly;
    auto requestBluetooth = [&] {
        auto *bt = transports_.value(static_cast<int>(TransportType::Bluetooth)).data();
        if (running_ && mayBluetooth && bt && peer.connectivity.bluetoothCapable &&
            !peer.identityFingerprint.isEmpty() && (!peer.bluetoothAddress.isEmpty() || !peer.bluetoothHintAddress.isEmpty()) &&
            bt->localAvailable() && !bt->peerReachable(peer)) bt->requestConnection(peer);
    };
    if (policy == TransportPolicy::BluetoothOnly || policy == TransportPolicy::PreferBluetooth)
        requestBluetooth();
    for (auto type : candidates(peer, policy)) {
        auto *t = transports_.value(static_cast<int>(type)).data();
        if (t && routeAvailable(peer, type) && t->sendFrame(peer, bytes)) {
            if (used) *used = type;
            if (description) *description = t->linkDescription(peer);
            return true;
        }
    }
    if (policy != TransportPolicy::BluetoothOnly && policy != TransportPolicy::PreferBluetooth)
        requestBluetooth();
    return false;
}

} // namespace ec
