#pragma once

#include <QList>
#include "core/Types.h"
#include <QByteArray>
#include <QJsonObject>

namespace ec::protocol {

constexpr quint32 MaxFrameBytes = 8 * 1024 * 1024;
constexpr int ProtocolVersion = 6;

QByteArray frame(const QJsonObject &object);
QList<QJsonObject> consume(QByteArray &buffer);

QJsonObject hello(const LocalIdentity &identity, const QString &bluetoothAddress = {});
bool verifyHelloExtension(const QJsonObject &object);
QString readReceiptId(const QString &messageId, const QString &readerId);
bool verifyHello(const QJsonObject &object);
QJsonObject encryptedMessage(const EncryptedEnvelope &envelope);
QJsonObject ack(const QString &messageId, const LocalIdentity &identity);
bool verifyAck(const QJsonObject &object, const QByteArray &signingPublicKey);

QJsonObject relay(const LocalIdentity &identity, const QString &targetId,
                  const QJsonObject &inner, TransportPolicy policy, int ttl = 4);
bool verifyRelay(const QJsonObject &object, QJsonObject *inner = nullptr);

} // namespace ec::protocol
