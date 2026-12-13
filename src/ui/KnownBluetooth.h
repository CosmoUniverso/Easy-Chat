#pragma once
#include "core/PeerManager.h"
#include "transport/bluetooth/BluetoothTransport.h"

namespace ec {
// A LAN identity alone does not establish a Bluetooth address. Only reuse
// an address learned from the prior authenticated Bluetooth HELLO.
inline void connectKnownBluetooth(const Conversation &conversation, const QString &localId,
                                  const PeerManager &peers, BluetoothTransport &bluetooth,
                                  TransportPolicy policy) {
    if (policy != TransportPolicy::BluetoothOnly && policy != TransportPolicy::PreferBluetooth) return;
    if (conversation.type != ConversationType::Direct || !bluetooth.localAvailable()) return;
    for (const auto &id : conversation.memberIds) {
        if (id == localId || !peers.hasPeer(id)) continue;
        const auto peer = peers.peer(id);
        if (peer.connectivity.bluetoothCapable && !peer.identityFingerprint.isEmpty() &&
            !peer.bluetoothAddress.isEmpty() && !bluetooth.peerReachable(peer))
            bluetooth.connectToDevice(peer.bluetoothAddress);
    }
}
}
