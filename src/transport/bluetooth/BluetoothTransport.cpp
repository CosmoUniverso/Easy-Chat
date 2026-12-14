#include <QCoreApplication>
#include "transport/bluetooth/BluetoothTransport.h"
#include "core/Protocol.h"

#include <QBluetoothLocalDevice>
#include <QUuid>
#include <QTimer>

namespace ec {

BluetoothTransport::BluetoothTransport(QObject *parent)
    : Transport(parent), server_(QBluetoothServiceInfo::RfcommProtocol, this) {
    discovery_.setParent(this);
    reconnectClock_.start();
    autoDiscoveryTimer_.setInterval(60000);
    connect(&autoDiscoveryTimer_, &QTimer::timeout, this, &BluetoothTransport::discoverServices);
    serviceDiscovery_.setUuidFilter(serviceUuid());
    connect(&serviceDiscovery_, &QBluetoothServiceDiscoveryAgent::serviceDiscovered, this,
        [this](const QBluetoothServiceInfo &service) {
            if (!running_ || !autoDiscoveryEnabled_) return;
            const auto address = service.device().address();
            if (address.isNull() || (service.serviceUuid() != serviceUuid() &&
                !service.serviceClassUuids().contains(serviceUuid()))) return;
            emit deviceFound(service.device().name(), address.toString());
            const auto adapters = QBluetoothLocalDevice::allDevices();
            if (adapters.isEmpty()) return;
            QBluetoothLocalDevice local(adapters.first().address());
            if (!local.isValid() || local.pairingStatus(address) == QBluetoothLocalDevice::Unpaired) return;
            // Never trigger an OS pairing prompt during background discovery.
            if (!connectedSocket(address.toString()) && !outgoing_.value(address.toString()))
                connectToDevice(address.toString());
        });

    connect(&serviceDiscovery_, &QBluetoothServiceDiscoveryAgent::errorOccurred, this, [this](QBluetoothServiceDiscoveryAgent::Error) { emit statusMessage(serviceDiscovery_.errorString()); });
    connect(&discovery_, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered, this,
            [this](const QBluetoothDeviceInfo &info) {
                if (!info.address().isNull())
                    emit deviceFound(info.name(), info.address().toString());
            });
    connect(&discovery_, &QBluetoothDeviceDiscoveryAgent::finished,
            this, &BluetoothTransport::scanFinished);
    connect(&discovery_, &QBluetoothDeviceDiscoveryAgent::canceled,
            this, &BluetoothTransport::scanFinished);
    connect(&server_, &QBluetoothServer::newConnection, this, [this] {
        while (server_.hasPendingConnections()) {
            if (auto *socket = server_.nextPendingConnection())
                attachSocket(socket);
        }
    });
    connect(&server_, &QBluetoothServer::errorOccurred, this,
            [this](QBluetoothServer::Error) {
                emit statusMessage(QCoreApplication::translate("EChat", "Errore Bluetooth server: codice %1").arg(static_cast<int>(server_.error())));
            });
}

QBluetoothUuid BluetoothTransport::serviceUuid() {
    return QBluetoothUuid(QUuid(QStringLiteral("7c7d1001-4d38-4c1c-9a75-0e4343000001")));
}

bool BluetoothTransport::localAvailable() const {
    const auto adapters = QBluetoothLocalDevice::allDevices();
    if (adapters.isEmpty()) return false;
    QBluetoothLocalDevice local(adapters.first().address());
    return local.isValid() && local.hostMode() != QBluetoothLocalDevice::HostPoweredOff;
}

bool BluetoothTransport::peerReachable(const Peer &peer) const {
    return !peer.bluetoothAddress.isEmpty() && connectedSocket(peer.bluetoothAddress) != nullptr;
}

void BluetoothTransport::setIdentity(const LocalIdentity &identity) { identity_ = identity; }

void BluetoothTransport::setAutomaticDiscovery(bool enabled) {
    autoDiscoveryEnabled_ = enabled;
    if (!enabled) {
        autoDiscoveryTimer_.stop();
        serviceDiscovery_.stop();
    } else if (running_) {
        autoDiscoveryTimer_.start();
        QTimer::singleShot(1000, this, &BluetoothTransport::discoverServices);
    }
}

void BluetoothTransport::discoverServices() {
    if (!running_ || !autoDiscoveryEnabled_ || !localAvailable() || discovery_.isActive() || serviceDiscovery_.isActive()) return;
    if (!server_.isListening()) {
        serviceInfo_ = server_.listen(serviceUuid(), QStringLiteral("EC Easy Chat"));
        if (!server_.isListening()) return;
    }
    serviceDiscovery_.clear();
    serviceDiscovery_.setUuidFilter(serviceUuid());
    serviceDiscovery_.start(QBluetoothServiceDiscoveryAgent::FullDiscovery);
}

void BluetoothTransport::start() {
    running_ = true;
    if (autoDiscoveryEnabled_) { autoDiscoveryTimer_.start(); QTimer::singleShot(3000, this, &BluetoothTransport::discoverServices); }
    if (!localAvailable()) {
        emit statusMessage(QCoreApplication::translate("EChat", "Bluetooth non disponibile o spento"));
        return;
    }
    if (server_.isListening()) return;

    serviceInfo_ = server_.listen(serviceUuid(), QStringLiteral("EC Easy Chat"));
    if (!server_.isListening()) {
        emit statusMessage(QCoreApplication::translate("EChat", "Impossibile avviare il servizio Bluetooth EC"));
        return;
    }
    emit statusMessage(QCoreApplication::translate("EChat", "EC Bluetooth RFCOMM in ascolto"));
}

void BluetoothTransport::stop() {
    running_ = false;
    autoDiscoveryTimer_.stop();
    serviceDiscovery_.stop();
    discovery_.stop();
    if (serviceInfo_.isValid()) serviceInfo_.unregisterService();
    server_.close();
    const auto copy = sockets_;
    for (auto *socket : copy) socket->disconnectFromService();
}

void BluetoothTransport::scan() {
    if (!localAvailable()) {
        emit statusMessage(QCoreApplication::translate("EChat", "Bluetooth non disponibile"));
        emit scanFinished();
        return;
    }
    if (serviceDiscovery_.isActive()) serviceDiscovery_.stop();
    if (discovery_.isActive()) discovery_.stop();
    discovery_.start(QBluetoothDeviceDiscoveryAgent::ClassicMethod);
    emit statusMessage(QCoreApplication::translate("EChat", "Scansione Bluetooth Classic avviata"));
}

void BluetoothTransport::connectToDevice(const QString &address) {
    const QBluetoothAddress target(address);
    if (target.isNull() || !localAvailable()) return;
    const QString key = target.toString();
    if (connectedSocket(key)) return;
    if (auto existing = outgoing_.value(key)) {
        if (existing->state() != QBluetoothSocket::SocketState::UnconnectedState) return;
        sockets_.remove(existing.data());
        existing->deleteLater();
        outgoing_.remove(key);
    }
    auto *socket = new QBluetoothSocket(QBluetoothServiceInfo::RfcommProtocol, this);
    outgoing_.insert(key, QPointer<QBluetoothSocket>(socket));
    attachSocket(socket);
    // Bound a stalled attempt without interrupting an established link.
    QTimer::singleShot(30000, socket, [this, socket] {
        if (socket->state() == QBluetoothSocket::SocketState::ConnectedState) return;
        sockets_.remove(socket);
        socket->abort();
        socket->deleteLater();
    });
    socket->connectToService(target, serviceUuid());
    emit statusMessage(QCoreApplication::translate("EChat", "Connessione Bluetooth a %1...").arg(address));
}

void BluetoothTransport::requestConnection(const Peer &peer) {
    if (peer.identityFingerprint.isEmpty() || !peer.connectivity.bluetoothCapable ||
        (peer.bluetoothAddress.isEmpty() && peer.bluetoothHintAddress.isEmpty()) || peerReachable(peer)) return;
    const QBluetoothAddress target(peer.bluetoothHintAddress.isEmpty() ? peer.bluetoothAddress : peer.bluetoothHintAddress);
    if (target.isNull()) return;
    const auto key = target.toString();
    const auto now = reconnectClock_.elapsed();
    if (nextReconnect_.value(key, -1) > now) return;
    nextReconnect_[key] = now + 15000;
    connectToDevice(key);
}

void BluetoothTransport::requestAutomaticConnection(const Peer &peer) {
    if (!running_ || !autoDiscoveryEnabled_ || discovery_.isActive() || serviceDiscovery_.isActive() || !localAvailable() || peerReachable(peer)) return;
    const QBluetoothAddress target(peer.bluetoothHintAddress.isEmpty() ? peer.bluetoothAddress : peer.bluetoothHintAddress);
    if (target.isNull()) return;
    const auto adapters = QBluetoothLocalDevice::allDevices();
    if (adapters.isEmpty()) return;
    QBluetoothLocalDevice local(adapters.first().address());
    if (!local.isValid() || local.pairingStatus(target) == QBluetoothLocalDevice::Unpaired) return;
    requestConnection(peer);
}

bool BluetoothTransport::sendFrame(const Peer &peer, const QByteArray &frame) {
    auto *socket = connectedSocket(peer.bluetoothAddress);
    if (!socket) return false;
    return socket->write(frame) == frame.size();
}

QBluetoothSocket *BluetoothTransport::connectedSocket(const QString &address) const {
    for (auto *socket : sockets_) {
        if (socket && socket->state() == QBluetoothSocket::SocketState::ConnectedState &&
            socket->peerAddress().toString().compare(address, Qt::CaseInsensitive) == 0)
            return socket;
    }
    return nullptr;
}

void BluetoothTransport::attachSocket(QBluetoothSocket *socket) {
    if (!socket || sockets_.contains(socket)) return;
    sockets_.insert(socket);

    connect(socket, &QBluetoothSocket::connected, this, [this, socket] {
        const QString address = socket->peerAddress().toString();
        sendHello(socket);
        emit connectionChanged(address, true);
        emit statusMessage(QCoreApplication::translate("EChat", "Bluetooth connesso: %1").arg(address));
    });

    connect(socket, &QIODevice::readyRead, this, [this, socket] {
        const QString address = socket->peerAddress().toString();
        emit bytesReceived(address, socket->readAll());
    });

    connect(socket, &QBluetoothSocket::disconnected, this, [this, socket] {
        const QString address = socket->peerAddress().toString();
        sockets_.remove(socket);
        emit connectionChanged(address, false);
        emit statusMessage(QCoreApplication::translate("EChat", "Bluetooth disconnesso: %1").arg(address));
        socket->deleteLater();
    });

    connect(socket, &QBluetoothSocket::errorOccurred, this,
            [this, socket](QBluetoothSocket::SocketError) {
                emit statusMessage(QCoreApplication::translate("EChat", "Bluetooth: %1").arg(socket->errorString()));
                if (socket->state() == QBluetoothSocket::SocketState::UnconnectedState) {
                    sockets_.remove(socket);
                    socket->deleteLater();
                }
            });

    if (socket->state() == QBluetoothSocket::SocketState::ConnectedState) {
        sendHello(socket);
        emit connectionChanged(socket->peerAddress().toString(), true);
    }
}

void BluetoothTransport::sendHello(QBluetoothSocket *socket) {
    if (identity_.userId.isEmpty() || !socket) return;
    socket->write(protocol::frame(protocol::hello(identity_)));
}

} // namespace ec
