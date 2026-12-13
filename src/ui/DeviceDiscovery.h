#pragma once
#include <QString>
class QWidget;
namespace ec {
class PeerManager;
class TransportManager;
class BluetoothTransport;
// Returns a selected reachable EChat LAN peer ID, or an empty string.
QString discoverDevices(QWidget *parent, PeerManager &peers, TransportManager &transports,
                        BluetoothTransport &bluetooth);
}
