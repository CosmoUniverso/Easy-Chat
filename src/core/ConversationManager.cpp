#include <QCoreApplication>
#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "core/Protocol.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/TransportManager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QStandardPaths>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <QtGlobal>
#include <algorithm>

namespace ec {
namespace {
constexpr int MeshTtl = 4;
constexpr qint64 SeenPacketLifetimeMs = 2 * 60 * 1000;
constexpr qint64 OutboxLifetimeMs = 7LL * 24 * 60 * 60 * 1000;
constexpr qint64 RelaySpoolLifetimeMs = 24LL * 60 * 60 * 1000;
constexpr int RelaySpoolMaxEntries = 256;
constexpr int RetryBatchSize = 64;
constexpr qint64 MaxFileBytes = 64LL * 1024 * 1024;
constexpr int FileChunkSize = 256 * 1024;
constexpr int MaxFileChunks = 1024;

QJsonObject makeMeshAnnounce(const LocalIdentity &identity) {
    return {
        {"type", "mesh-announce"},
        {"packetId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
        {"originId", identity.userId},
        {"ttl", MeshTtl},
        {"hello", protocol::hello(identity)}
    };
}

QJsonObject objectFromBytes(const QByteArray &bytes) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(bytes, &error);
    return error.error == QJsonParseError::NoError && doc.isObject() ? doc.object() : QJsonObject{};
}

QString safeIncomingFileName(const QString &raw) {
    QString name = QFileInfo(raw).fileName().left(180);
    const QString forbidden = QStringLiteral("<>:\"/\\|?*");
    for (qsizetype i = 0; i < name.size(); ++i) {
        const ushort u = name.at(i).unicode();
        if (u < 0x20 || forbidden.contains(name.at(i))) name[i] = QChar('_');
    }
    while (name.endsWith(' ') || name.endsWith('.')) name.chop(1);
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral(".."))
        name = QStringLiteral("echat-file");

    const QString upperBase = name.section('.', 0, 0).toUpper();
    static const QSet<QString> reserved = {
        QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
        QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"), QStringLiteral("COM9"),
        QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"), QStringLiteral("LPT4"),
        QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"), QStringLiteral("LPT9")
    };
    if (reserved.contains(upperBase)) name.prepend('_');
    return name;
}
}

ConversationManager::ConversationManager(Database &db, CryptoEngine &crypto, PeerManager &peers,
                                         TransportManager &transports, const LocalIdentity &identity,
                                         QObject *parent)
    : QObject(parent), db_(db), crypto_(crypto), peers_(peers), transports_(transports), identity_(identity) {
    for (const auto &c : db_.conversations()) conversations_.insert(c.id, c);
    connect(&transports_, &TransportManager::bytesReceived, this, &ConversationManager::onBytes);

    connect(&peers_, &PeerManager::peerUpdated, this, [this](const Peer &peer) {
        for (auto it = conversations_.begin(); it != conversations_.end(); ++it) {
            Conversation &c = it.value();
            if (c.type != ConversationType::Direct || !c.memberIds.contains(peer.userId)) continue;
            const QString displayName = peer.username.isEmpty() ? peer.userId : peer.username;
            if (c.name == displayName) continue;
            c.name = displayName;
            db_.saveConversation(c);
            emit conversationUpdated(c);
        }
        QTimer::singleShot(0, this, [this, peerId = peer.userId] {
            materializePendingPeerDeliveries(peerId);
            retryPersistentQueues();
        });
    });

    meshAnnounceTimer_.setInterval(10000);
    connect(&meshAnnounceTimer_, &QTimer::timeout, this, &ConversationManager::broadcastIdentity);
    meshAnnounceTimer_.start();
    QTimer::singleShot(1500, this, &ConversationManager::broadcastIdentity);

    retryTimer_.setInterval(2000);
    connect(&retryTimer_, &QTimer::timeout, this, &ConversationManager::retryPersistentQueues);
    retryTimer_.start();
    QTimer::singleShot(1000, this, &ConversationManager::retryPersistentQueues);
}

QList<Conversation> ConversationManager::conversations() const { return conversations_.values(); }
QList<Message> ConversationManager::messages(const QString &conversationId) const { return db_.messages(conversationId); }
Message ConversationManager::message(const QString &messageId) const { return db_.messageById(messageId); }
Conversation ConversationManager::conversation(const QString &id) const { return conversations_.value(id); }

QString ConversationManager::deliveryIndicator(const QString &messageId) const {
    const QStringList states = db_.deliveryStates(messageId);
    if (states.isEmpty()) return {};
    int delivered = 0;
    bool sent = false;
    bool pending = false;
    for (const auto &state : states) {
        if (state == QStringLiteral("delivered") || state == QStringLiteral("read")) ++delivered;
        else if (state == QStringLiteral("sent")) sent = true;
        else if (state.startsWith(QStringLiteral("pending"))) pending = true;
    }
    if (delivered == states.size()) return states.size() == 1 ? QStringLiteral("✓✓") : QStringLiteral("✓✓ %1/%2").arg(delivered).arg(states.size());
    if (delivered > 0) return QStringLiteral("✓ %1/%2").arg(delivered).arg(states.size());
    if (sent) return QStringLiteral("✓");
    if (pending) return QStringLiteral("…");
    return QStringLiteral("!");
}

bool ConversationManager::allRecipientsRead(const QString &messageId) const {
    const auto states = db_.deliveryStates(messageId);
    if (states.isEmpty()) return false;
    for (const auto &state : states) if (state != QStringLiteral("read")) return false;
    return true;
}

void ConversationManager::setReadReceiptsEnabled(bool enabled) {
    readReceiptsEnabled_ = enabled;
    if (!enabled) {
        db_.cancelReadReceipts();
        emit reliabilityStateChanged();
    }
}

void ConversationManager::markConversationViewed(const QString &conversationId, TransportPolicy policy, bool receiptsEnabled) {
    if (!conversations_.contains(conversationId)) return;
    const auto ids = db_.unviewedMessageIds(conversationId);
    const auto c = conversations_.value(conversationId);
    bool queued = false;
    for (const auto &messageId : ids) {
        const auto m = db_.messageById(messageId);
        if (m.id.isEmpty() || m.senderId == identity_.userId) continue;
        if (!receiptsEnabled || !readReceiptsEnabled_ || !peers_.hasPeer(m.senderId) || !peers_.peer(m.senderId).connectivity.readReceiptsCapable) {
            db_.markIncomingViewed(m.id);
            continue;
        }
        const auto peer = peers_.peer(m.senderId);
        const auto id = protocol::readReceiptId(m.id, identity_.userId);
        if (!db_.deliveryStates(id).isEmpty()) { db_.markIncomingViewed(m.id); continue; }
        Message receipt;
        receipt.id = id; receipt.conversationId = c.id; receipt.senderId = identity_.userId;
        receipt.kind = QStringLiteral("read-receipt"); receipt.targetMessageId = m.id;
        receipt.conversationType = c.type; receipt.conversationMembers = c.memberIds;
        receipt.timestampMs = QDateTime::currentMSecsSinceEpoch();
        try {
            auto object = protocol::encryptedMessage(crypto_.encryptFor(receipt, identity_, peer));
            // Older v6 clients ignore this frame type instead of treating it as text.
            object["type"] = QStringLiteral("read-receipt");
            queueOutbound(peer.userId, object, policy, QStringLiteral("read-receipt"), id, receipt.timestampMs);
            db_.saveDelivery(id, peer.userId, QStringLiteral("pending-retry"));
            db_.markIncomingViewed(m.id);
            queued = true;
        } catch (const std::exception &e) { emit protocolError(QString::fromUtf8(e.what())); }
    }
    if (queued) QTimer::singleShot(0, this, &ConversationManager::retryPersistentQueues);
    markConversationRead(conversationId);
}

QString ConversationManager::reliabilitySummary() const {
    return QCoreApplication::translate("EChat", "coda %1 · relay store %2").arg(db_.outboxCount()).arg(db_.relaySpoolCount());
}

bool ConversationManager::conversationPinned(const QString &conversationId) const {
    return db_.conversationPinned(conversationId);
}

void ConversationManager::setConversationPinned(const QString &conversationId, bool pinned) {
    if (!conversations_.contains(conversationId)) return;
    if (db_.conversationPinned(conversationId) == pinned) return;
    db_.setConversationPinned(conversationId, pinned);
    emit conversationLocalStateChanged(conversationId);
}

int ConversationManager::unreadCount(const QString &conversationId) const {
    return db_.conversationUnreadCount(conversationId);
}

void ConversationManager::markConversationRead(const QString &conversationId) {
    if (!conversations_.contains(conversationId) || db_.conversationUnreadCount(conversationId) == 0) return;
    db_.markConversationRead(conversationId, QDateTime::currentMSecsSinceEpoch());
    emit conversationLocalStateChanged(conversationId);
}

void ConversationManager::markConversationUnread(const QString &conversationId) {
    if (!conversations_.contains(conversationId)) return;
    const int before = db_.conversationUnreadCount(conversationId);
    db_.markConversationUnread(conversationId);
    if (before < 1) emit conversationLocalStateChanged(conversationId);
}

QString ConversationManager::conversationDraft(const QString &conversationId) const {
    return db_.conversationDraft(conversationId);
}

void ConversationManager::setConversationDraft(const QString &conversationId, const QString &draft) {
    if (!conversations_.contains(conversationId)) return;
    db_.setConversationDraft(conversationId, draft);
}

Message ConversationManager::latestMessage(const QString &conversationId) const {
    return db_.latestMessage(conversationId);
}

qint64 ConversationManager::lastActivityMs(const QString &conversationId) const {
    const qint64 messageTime = db_.lastMessageTimestamp(conversationId);
    const qint64 metadataTime = conversations_.contains(conversationId) ? conversations_.value(conversationId).updatedAtMs : 0;
    return qMax(messageTime, metadataTime);
}

QString ConversationManager::ensureDirectConversation(const QString &peerId) {
    QStringList ids{identity_.userId, peerId};
    std::sort(ids.begin(), ids.end());
    const QString id = QString::fromLatin1(QCryptographicHash::hash(ids.join('|').toUtf8(), QCryptographicHash::Sha256).toHex());
    if (!conversations_.contains(id)) {
        Conversation c;
        c.id = id;
        c.type = ConversationType::Direct;
        c.memberIds = ids;
        c.name = peers_.hasPeer(peerId) ? peers_.peer(peerId).username : peerId;
        conversations_[id] = c;
        db_.saveConversation(c);
        emit conversationUpdated(c);
    }
    return id;
}

QString ConversationManager::createGroup(const QString &name, const QStringList &peerIds) {
    QSet<QString> unique;
    for (const auto &id : peerIds) unique.insert(id);
    unique.insert(identity_.userId);
    Conversation c;
    c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    c.type = ConversationType::Group;
    c.name = name.trimmed().isEmpty() ? QStringLiteral("Gruppo EChat") : name.trimmed().left(80);
    c.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    c.memberIds = unique.values();
    std::sort(c.memberIds.begin(), c.memberIds.end());
    conversations_[c.id] = c;
    db_.saveConversation(c);
    emit conversationUpdated(c);

    Message control;
    control.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    control.conversationId = c.id;
    control.senderId = identity_.userId;
    control.kind = QStringLiteral("group-update");
    control.timestampMs = c.updatedAtMs;
    control.conversationType = ConversationType::Group;
    control.conversationName = c.name;
    control.conversationMembers = c.memberIds;
    sendControlMessage(control, c.memberIds, TransportPolicy::Auto);
    return c.id;
}

bool ConversationManager::updateGroup(const QString &conversationId, const QString &name,
                                      const QStringList &addedPeerIds, TransportPolicy policy) {
    if (!conversations_.contains(conversationId)) return false;
    Conversation c = conversations_.value(conversationId);
    if (c.type != ConversationType::Group || !c.memberIds.contains(identity_.userId)) return false;

    bool changed = false;
    const QString trimmedName = name.trimmed();
    if (!trimmedName.isEmpty() && trimmedName != c.name) {
        c.name = trimmedName.left(80);
        changed = true;
    }

    QSet<QString> members;
    for (const auto &id : c.memberIds) members.insert(id);
    members.insert(identity_.userId);
    for (const auto &peerId : addedPeerIds) {
        if (peerId.isEmpty() || peerId == identity_.userId || !peers_.hasPeer(peerId)) continue;
        if (!members.contains(peerId)) {
            members.insert(peerId);
            changed = true;
        }
    }
    if (!changed) return false;

    c.memberIds = members.values();
    std::sort(c.memberIds.begin(), c.memberIds.end());
    c.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    conversations_[c.id] = c;
    db_.saveConversation(c);
    emit conversationUpdated(c);

    Message control;
    control.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    control.conversationId = c.id;
    control.senderId = identity_.userId;
    control.kind = QStringLiteral("group-update");
    control.timestampMs = c.updatedAtMs;
    control.conversationType = ConversationType::Group;
    control.conversationName = c.name;
    control.conversationMembers = c.memberIds;
    sendControlMessage(control, c.memberIds, policy);
    return true;
}

bool ConversationManager::relayPossible(const QString &targetPeerId, TransportPolicy policy) const {
    for (const auto &candidate : peers_.peers()) {
        if (candidate.userId == targetPeerId || candidate.userId == identity_.userId) continue;
        if (!candidate.connectivity.meshCapable) continue;
        if (!transports_.candidates(candidate, policy).isEmpty()) return true;
    }
    return false;
}

bool ConversationManager::sendObjectToPeer(const Peer &peer, const QJsonObject &object,
                                           TransportPolicy policy, QString *routeDescription) {
    const QByteArray directWire = protocol::frame(object);
    TransportType used{};
    QString description;
    if (transports_.send(peer, directWire, policy, &used, &description)) {
        if (routeDescription) *routeDescription = description.isEmpty() ? transportName(used) : description;
        return true;
    }

    QJsonObject relay = protocol::relay(identity_, peer.userId, object, policy, MeshTtl);
    const QString packetId = relay.value("packetId").toString();
    markPacketSeen(packetId);
    if (floodRelay(relay, policy)) {
        if (routeDescription) *routeDescription = QStringLiteral("Relay P2P");
        return true;
    }
    return false;
}

qint64 ConversationManager::retryDelayMs(int attempts, bool awaitingAck) {
    const qint64 base = awaitingAck ? 10000 : 2000;
    const int shift = qBound(0, attempts, 5);
    return qMin<qint64>(60000, base * (1LL << shift));
}

QString ConversationManager::outboxId(const QString &kind, const QString &logicalId, const QString &targetId) {
    return QStringLiteral("%1|%2|%3").arg(kind).arg(logicalId).arg(targetId);
}

void ConversationManager::queueOutbound(const QString &targetId, const QJsonObject &object, TransportPolicy policy,
                                        const QString &kind, const QString &logicalId, qint64 firstAttemptMs) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    OutboxEntry e;
    e.id = outboxId(kind, logicalId, targetId);
    e.targetId = targetId;
    e.payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
    e.policy = policy;
    e.kind = kind;
    e.logicalId = logicalId;
    e.createdAtMs = now;
    e.nextAttemptMs = firstAttemptMs;
    e.expiresAtMs = now + OutboxLifetimeMs;
    e.attempts = 0;
    db_.saveOutbox(e);
    emit reliabilityStateChanged();
}

bool ConversationManager::sendControlMessage(const Message &message, const QStringList &recipientIds,
                                             TransportPolicy policy) {
    bool accepted = false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const QString &recipientId : recipientIds) {
        if (recipientId == identity_.userId || !peers_.hasPeer(recipientId)) continue;
        accepted = true;
        const Peer recipient = peers_.peer(recipientId);
        try {
            const QJsonObject object = protocol::encryptedMessage(crypto_.encryptFor(message, identity_, recipient));
            db_.saveDelivery(message.id, recipientId, QStringLiteral("pending-retry"));
            queueOutbound(recipientId, object, policy, QStringLiteral("message"), message.id, now);

            QString route;
            if (sendObjectToPeer(recipient, object, policy, &route)) {
                db_.saveDelivery(message.id, recipientId, QStringLiteral("sent"), route);
                db_.updateOutboxRetry(outboxId(QStringLiteral("message"), message.id, recipientId),
                                      now + retryDelayMs(0, true), 1);
            } else {
                db_.updateOutboxRetry(outboxId(QStringLiteral("message"), message.id, recipientId),
                                      now + retryDelayMs(0, false), 1);
            }
        } catch (const std::exception &e) {
            db_.saveDelivery(message.id, recipientId, QStringLiteral("crypto-error"));
            emit protocolError(QString::fromUtf8(e.what()));
        }
    }
    return accepted;
}

bool ConversationManager::sendMessage(const QString &conversationId, const QString &text, TransportPolicy policy,
                                      const QString &replyToMessageId) {
    if (!conversations_.contains(conversationId) || text.trimmed().isEmpty()) return false;
    if (!replyToMessageId.isEmpty()) {
        const Message replyTarget = db_.messageById(replyToMessageId);
        if (replyTarget.id.isEmpty() || replyTarget.conversationId != conversationId) return false;
    }

    // A newly selected routing policy applies to already queued E2EE messages in
    // this conversation too. Otherwise an old BluetoothOnly/LanOnly choice can
    // strand older messages while newer messages use the newly selected route.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool wokeQueuedMessages = adoptPolicyForQueuedMessages(conversationId, policy, now);
    if (wokeQueuedMessages) {
        emit reliabilityStateChanged();
        QTimer::singleShot(0, this, &ConversationManager::retryPersistentQueues);
    }

    const Conversation c = conversations_.value(conversationId);
    Message m;
    m.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m.kind = QStringLiteral("text");
    m.conversationId = c.id;
    m.senderId = identity_.userId;
    m.text = text;
    m.replyToMessageId = replyToMessageId;
    m.timestampMs = QDateTime::currentMSecsSinceEpoch();
    m.conversationType = c.type;
    m.conversationName = c.name;
    m.conversationMembers = c.memberIds;
    db_.saveMessage(m, QStringLiteral("local"));
    emit messageAdded(m);

    bool accepted = false;
    for (const QString &recipientId : c.memberIds) {
        if (recipientId == identity_.userId) continue;
        accepted = true;
        if (!peers_.hasPeer(recipientId)) {
            db_.saveDelivery(m.id, recipientId, QStringLiteral("pending-peer"));
            emit deliveryInfo(m.id, QCoreApplication::translate("EChat", "%1: identita' non ancora conosciuta; messaggio conservato").arg(recipientId));
            continue;
        }
        const Peer recipient = peers_.peer(recipientId);
        try {
            const auto envelope = crypto_.encryptFor(m, identity_, recipient);
            const QJsonObject object = protocol::encryptedMessage(envelope);
            db_.saveDelivery(m.id, recipientId, QStringLiteral("pending-retry"));
            queueOutbound(recipientId, object, policy, QStringLiteral("message"), m.id, now);

            QString route;
            if (sendObjectToPeer(recipient, object, policy, &route)) {
                db_.saveDelivery(m.id, recipientId, QStringLiteral("sent"), route);
                db_.updateOutboxRetry(outboxId(QStringLiteral("message"), m.id, recipientId),
                                      now + retryDelayMs(0, true), 1);
                emit deliveryInfo(m.id, QCoreApplication::translate("EChat", "%1 via %2 · in attesa di ACK").arg(recipient.username, route));
            } else {
                db_.saveDelivery(m.id, recipientId, QStringLiteral("pending-retry"));
                db_.updateOutboxRetry(outboxId(QStringLiteral("message"), m.id, recipientId),
                                      now + retryDelayMs(0, false), 1);
                emit deliveryInfo(m.id, QCoreApplication::translate("EChat", "%1: accodato, nessuna route disponibile").arg(recipient.username));
            }
        } catch (const std::exception &e) {
            db_.saveDelivery(m.id, recipientId, QStringLiteral("crypto-error"));
            emit protocolError(QString::fromUtf8(e.what()));
        }
    }
    return accepted;
}

bool ConversationManager::editOwnMessage(const QString &messageId, const QString &text, TransportPolicy policy) {
    const QString nextText = text.trimmed();
    const Message original = db_.messageById(messageId);
    if (nextText.isEmpty() || original.id.isEmpty() || original.senderId != identity_.userId ||
        original.kind != QStringLiteral("text") || original.text == nextText ||
        !conversations_.contains(original.conversationId)) return false;

    const Conversation c = conversations_.value(original.conversationId);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    Message control;
    control.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    control.conversationId = c.id;
    control.senderId = identity_.userId;
    control.kind = QStringLiteral("edit");
    control.targetMessageId = original.id;
    control.text = nextText;
    control.timestampMs = now;
    control.editedAtMs = now;
    control.conversationType = c.type;
    control.conversationName = c.name;
    control.conversationMembers = c.memberIds;

    db_.saveMessageEdit(original.id, identity_.userId, c.id, nextText, now);
    if (!db_.updateMessageText(original.id, identity_.userId, c.id, nextText, now)) return false;
    emit messageUpdated(db_.messageById(original.id));

    sendControlMessage(control, c.memberIds, policy);
    return true;
}

bool ConversationManager::deleteOwnMessage(const QString &messageId, TransportPolicy policy) {
    const Message original = db_.messageById(messageId);
    if (original.id.isEmpty() || original.senderId != identity_.userId ||
        !conversations_.contains(original.conversationId)) return false;

    const Conversation c = conversations_.value(original.conversationId);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    Message control;
    control.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    control.conversationId = c.id;
    control.senderId = identity_.userId;
    control.kind = QStringLiteral("delete");
    control.targetMessageId = original.id;
    control.timestampMs = now;
    control.conversationType = c.type;
    control.conversationName = c.name;
    control.conversationMembers = c.memberIds;

    db_.saveMessageTombstone(original.id, identity_.userId, c.id, now);
    if (original.kind == QStringLiteral("file")) {
        const FileTransfer transfer = db_.fileTransferForMessage(original.id);
        if (!transfer.id.isEmpty() && transfer.state != QStringLiteral("sent")) {
            db_.cancelFileTransferQueues(transfer.id);
            for (const QString &recipientId : c.memberIds) {
                if (recipientId != identity_.userId)
                    db_.deleteOutboxFor(original.id, recipientId, QStringLiteral("message"));
            }
            emit fileTransferUpdated(transfer.id);
        }
    }
    db_.deleteMessage(original.id);
    emit messageRemoved(c.id, original.id);
    emit reliabilityStateChanged();

    sendControlMessage(control, c.memberIds, policy);
    return true;
}

FileTransfer ConversationManager::fileTransfer(const QString &transferId) const {
    return db_.fileTransfer(transferId);
}

FileTransfer ConversationManager::fileTransferForMessage(const QString &messageId) const {
    return db_.fileTransferForMessage(messageId);
}

QList<FileTransfer> ConversationManager::fileTransfers(const QString &conversationId, int limit) const {
    return db_.fileTransfers(conversationId, limit);
}

int ConversationManager::fileTransferProgress(const QString &transferId) const {
    const FileTransfer t = db_.fileTransfer(transferId);
    if (t.id.isEmpty()) return 0;
    if (t.state == QStringLiteral("received") || t.state == QStringLiteral("sent")) return 100;
    if (t.totalChunks <= 0) return t.fileSize == 0 ? 100 : 0;
    if (t.direction == FileTransferDirection::Incoming) {
        return qBound(0, (db_.receivedFileChunkCount(t.id) * 100) / t.totalChunks, 100);
    }
    const int total = db_.totalFileChunkDeliveryCount(t.id);
    if (total <= 0) return 0;
    return qBound(0, (db_.deliveredFileChunkDeliveryCount(t.id) * 100) / total, 100);
}

QString ConversationManager::fileTransferStatus(const QString &transferId) const {
    const FileTransfer t = db_.fileTransfer(transferId);
    if (t.id.isEmpty()) return QStringLiteral("trasferimento non disponibile");
    const int progress = fileTransferProgress(transferId);
    if (t.state == QStringLiteral("received")) return QStringLiteral("ricevuto · 100%");
    if (t.state == QStringLiteral("sent")) return QStringLiteral("inviato · 100%");
    if (t.state == QStringLiteral("failed-hash")) return QStringLiteral("errore verifica SHA-256");
    if (t.state == QStringLiteral("failed")) return QStringLiteral("trasferimento fallito");
    if (t.state == QStringLiteral("cancelled")) return QStringLiteral("annullato");
    if (t.direction == FileTransferDirection::Incoming)
        return QStringLiteral("ricezione · %1%").arg(progress);
    return progress > 0 ? QStringLiteral("invio · %1%").arg(progress)
                        : QStringLiteral("in coda");
}

TransportPolicy ConversationManager::filePolicyForPeer(const Peer &peer, TransportPolicy requested) const {
    if (requested != TransportPolicy::Auto) return requested;
    const RouteState routes = transports_.routesFor(peer);
    if (routes.lan) return TransportPolicy::PreferLan;
    if (routes.bluetooth) return TransportPolicy::PreferBluetooth;
    return TransportPolicy::Auto;
}

bool ConversationManager::sendFile(const QString &conversationId, const QString &filePath,
                                   TransportPolicy policy) {
    if (!conversations_.contains(conversationId)) return false;
    const qint64 policyNow = QDateTime::currentMSecsSinceEpoch();
    if (adoptPolicyForQueuedMessages(conversationId, policy, policyNow)) {
        emit reliabilityStateChanged();
        QTimer::singleShot(0, this, &ConversationManager::retryPersistentQueues);
    }
    QFile file(filePath);
    QFileInfo info(filePath);
    if (!info.exists() || !info.isFile() || !file.open(QIODevice::ReadOnly)) return false;
    const qint64 size = info.size();
    if (size < 0 || size > MaxFileBytes) {
        emit protocolError(QStringLiteral("File troppo grande: limite attuale %1 MiB").arg(MaxFileBytes / (1024 * 1024)));
        return false;
    }

    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&file)) return false;
    const QByteArray digest = hasher.result();
    file.seek(0);

    const Conversation c = conversations_.value(conversationId);
    bool hasConversationRecipient = false;
    for (const QString &memberId : c.memberIds) {
        if (memberId != identity_.userId) { hasConversationRecipient = true; break; }
    }
    if (!hasConversationRecipient) return false;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const QString transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const int totalChunks = size == 0 ? 0 : static_cast<int>((size + FileChunkSize - 1) / FileChunkSize);
    if (totalChunks > MaxFileChunks) return false;

    Message offer;
    offer.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    offer.conversationId = c.id;
    offer.senderId = identity_.userId;
    offer.kind = QStringLiteral("file");
    offer.fileTransferId = transferId;
    offer.fileName = info.fileName().left(255);
    offer.fileMimeType = QMimeDatabase().mimeTypeForFile(info).name();
    offer.fileSize = size;
    offer.fileSha256 = digest;
    offer.fileChunkCount = totalChunks;
    offer.timestampMs = now;
    offer.conversationType = c.type;
    offer.conversationName = c.name;
    offer.conversationMembers = c.memberIds;

    FileTransfer transfer;
    transfer.id = transferId;
    transfer.messageId = offer.id;
    transfer.conversationId = c.id;
    transfer.senderId = identity_.userId;
    transfer.direction = FileTransferDirection::Outgoing;
    transfer.fileName = offer.fileName;
    transfer.mimeType = offer.fileMimeType;
    transfer.fileSize = size;
    transfer.sha256 = digest;
    transfer.chunkSize = FileChunkSize;
    transfer.totalChunks = totalChunks;
    transfer.localPath = info.absoluteFilePath();
    transfer.state = QStringLiteral("queued");
    transfer.createdAtMs = now;
    transfer.updatedAtMs = now;
    db_.saveFileTransfer(transfer);
    db_.saveMessage(offer, QStringLiteral("local"));
    emit messageAdded(offer);
    emit fileTransferUpdated(transferId);

    for (const QString &recipientId : c.memberIds) {
        if (recipientId == identity_.userId) continue;
        if (!peers_.hasPeer(recipientId)) {
            db_.saveDelivery(offer.id, recipientId, QStringLiteral("pending-peer"));
            continue;
        }
        const Peer recipient = peers_.peer(recipientId);
        const TransportPolicy effective = filePolicyForPeer(recipient, policy);
        try {
            const QJsonObject object = protocol::encryptedMessage(crypto_.encryptFor(offer, identity_, recipient));
            db_.saveDelivery(offer.id, recipientId, QStringLiteral("pending-retry"));
            queueOutbound(recipientId, object, effective, QStringLiteral("message"), offer.id, now);
            QString route;
            if (sendObjectToPeer(recipient, object, effective, &route)) {
                db_.saveDelivery(offer.id, recipientId, QStringLiteral("sent"), route);
                db_.updateOutboxRetry(outboxId(QStringLiteral("message"), offer.id, recipientId),
                                      now + retryDelayMs(0, true), 1);
            }
        } catch (const std::exception &e) {
            db_.saveDelivery(offer.id, recipientId, QStringLiteral("crypto-error"));
            emit protocolError(QString::fromUtf8(e.what()));
        }
    }
    if (!queueFileChunks(transfer, c, policy)) {
        if (size > 0) {
            db_.updateFileTransferState(transferId, QStringLiteral("failed"));
            Message cleanup;
            cleanup.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            cleanup.conversationId = c.id;
            cleanup.senderId = identity_.userId;
            cleanup.kind = QStringLiteral("delete");
            cleanup.targetMessageId = offer.id;
            cleanup.timestampMs = QDateTime::currentMSecsSinceEpoch();
            cleanup.conversationType = c.type;
            cleanup.conversationName = c.name;
            cleanup.conversationMembers = c.memberIds;
            sendControlMessage(cleanup, c.memberIds, policy);
        }
        emit fileTransferUpdated(transferId);
        return size == 0;
    }
    if (size == 0) {
        db_.updateFileTransferState(transferId, QStringLiteral("sent"));
        emit fileTransferUpdated(transferId);
    } else {
        db_.updateFileTransferState(transferId, QStringLiteral("sending"));
        emit fileTransferUpdated(transferId);
        QTimer::singleShot(0, this, &ConversationManager::retryPersistentQueues);
    }
    return true;
}

bool ConversationManager::queueFileChunks(const FileTransfer &transfer, const Conversation &conversation,
                                          TransportPolicy policy) {
    if (transfer.fileSize == 0) return true;
    QFile file(transfer.localPath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    for (int index = 0; index < transfer.totalChunks; ++index) {
        const QByteArray data = file.read(transfer.chunkSize);
        if (data.isEmpty() && !file.atEnd()) return false;
        Message chunk;
        chunk.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        chunk.conversationId = conversation.id;
        chunk.senderId = identity_.userId;
        chunk.kind = QStringLiteral("file-chunk");
        chunk.targetMessageId = transfer.messageId;
        chunk.fileTransferId = transfer.id;
        chunk.fileName = transfer.fileName;
        chunk.fileMimeType = transfer.mimeType;
        chunk.fileSize = transfer.fileSize;
        chunk.fileSha256 = transfer.sha256;
        chunk.fileChunkIndex = index;
        chunk.fileChunkCount = transfer.totalChunks;
        chunk.fileChunkData = data;
        chunk.timestampMs = now;
        chunk.conversationType = conversation.type;
        chunk.conversationName = conversation.name;
        chunk.conversationMembers = conversation.memberIds;
        db_.saveFileChunk(transfer.id, index, chunk.id, false);

        for (const QString &recipientId : conversation.memberIds) {
            if (recipientId == identity_.userId || !peers_.hasPeer(recipientId)) continue;
            const Peer recipient = peers_.peer(recipientId);
            const TransportPolicy effective = filePolicyForPeer(recipient, policy);
            try {
                const QJsonObject object = protocol::encryptedMessage(crypto_.encryptFor(chunk, identity_, recipient));
                db_.saveDelivery(chunk.id, recipientId, QStringLiteral("pending-retry"));
                // Stagger the first batch very slightly so the visible file offer is normally delivered first.
                queueOutbound(recipientId, object, effective, QStringLiteral("message"), chunk.id,
                              now + 400 + (index / 32) * 250);
            } catch (const std::exception &e) {
                db_.saveDelivery(chunk.id, recipientId, QStringLiteral("crypto-error"));
                emit protocolError(QString::fromUtf8(e.what()));
            }
        }
    }
    return true;
}

bool ConversationManager::queueFileChunksForPeer(const FileTransfer &transfer, const Conversation &conversation,
                                                     const Peer &recipient, TransportPolicy policy,
                                                     qint64 firstAttemptMs) {
    if (transfer.state == QStringLiteral("cancelled") || transfer.state == QStringLiteral("failed")) return false;
    if (transfer.fileSize == 0) return true;
    QFile file(transfer.localPath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const TransportPolicy effective = filePolicyForPeer(recipient, policy);

    for (int index = 0; index < transfer.totalChunks; ++index) {
        const QByteArray data = file.read(transfer.chunkSize);
        if (data.isEmpty() && !file.atEnd()) return false;
        QString chunkMessageId = db_.fileChunkMessageId(transfer.id, index);
        if (chunkMessageId.isEmpty()) {
            chunkMessageId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            db_.saveFileChunk(transfer.id, index, chunkMessageId, false);
        }

        Message chunk;
        chunk.id = chunkMessageId;
        chunk.conversationId = conversation.id;
        chunk.senderId = identity_.userId;
        chunk.kind = QStringLiteral("file-chunk");
        chunk.targetMessageId = transfer.messageId;
        chunk.fileTransferId = transfer.id;
        chunk.fileName = transfer.fileName;
        chunk.fileMimeType = transfer.mimeType;
        chunk.fileSize = transfer.fileSize;
        chunk.fileSha256 = transfer.sha256;
        chunk.fileChunkIndex = index;
        chunk.fileChunkCount = transfer.totalChunks;
        chunk.fileChunkData = data;
        chunk.timestampMs = transfer.createdAtMs;
        chunk.conversationType = conversation.type;
        chunk.conversationName = conversation.name;
        chunk.conversationMembers = conversation.memberIds;

        try {
            const QJsonObject object = protocol::encryptedMessage(crypto_.encryptFor(chunk, identity_, recipient));
            db_.saveDelivery(chunk.id, recipient.userId, QStringLiteral("pending-retry"));
            queueOutbound(recipient.userId, object, effective, QStringLiteral("message"), chunk.id,
                          firstAttemptMs + 400 + (index / 32) * 250);
        } catch (const std::exception &e) {
            db_.saveDelivery(chunk.id, recipient.userId, QStringLiteral("crypto-error"));
            emit protocolError(QString::fromUtf8(e.what()));
            return false;
        }
    }
    return true;
}

QString ConversationManager::incomingFilePath(const QString &fileName, const QString &transferId,
                                               bool partial) const {
    QString base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (base.isEmpty()) base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir dir(base);
    if (!dir.mkpath(QStringLiteral("EChat"))) return {};
    dir.cd(QStringLiteral("EChat"));
    if (partial) return dir.filePath(QStringLiteral(".%1.part").arg(transferId));

    QString safeName = safeIncomingFileName(fileName);
    QString candidate = dir.filePath(safeName);
    if (!QFileInfo::exists(candidate)) return candidate;
    const QFileInfo fi(safeName);
    const QString baseName = fi.completeBaseName().isEmpty() ? QStringLiteral("echat-file") : fi.completeBaseName();
    const QString suffix = fi.completeSuffix();
    for (int n = 1; n < 10000; ++n) {
        const QString name = suffix.isEmpty()
            ? QStringLiteral("%1 (%2)").arg(baseName).arg(n)
            : QStringLiteral("%1 (%2).%3").arg(baseName).arg(n).arg(suffix);
        candidate = dir.filePath(name);
        if (!QFileInfo::exists(candidate)) return candidate;
    }
    return dir.filePath(transferId + QStringLiteral("-") + safeName);
}

bool ConversationManager::handleFileOffer(const Message &message, const Peer &sender) {
    if (message.fileTransferId.isEmpty() || message.fileSha256.size() != QCryptographicHash::hashLength(QCryptographicHash::Sha256) ||
        message.fileSize < 0 || message.fileSize > MaxFileBytes || message.fileChunkCount < 0 ||
        message.fileChunkCount > MaxFileChunks) return false;
    if (db_.messageTombstoneSender(message.id) == message.senderId) return true;
    const int expectedChunks = message.fileSize == 0 ? 0 : static_cast<int>((message.fileSize + FileChunkSize - 1) / FileChunkSize);
    if (message.fileChunkCount != expectedChunks) return false;

    if (!conversations_.contains(message.conversationId)) {
        Conversation c;
        c.id = message.conversationId;
        c.type = message.conversationType;
        c.name = message.conversationType == ConversationType::Group ? message.conversationName : sender.username;
        c.memberIds = message.conversationMembers;
        if (c.memberIds.isEmpty()) c.memberIds = {identity_.userId, sender.userId};
        if (c.type == ConversationType::Group) c.updatedAtMs = message.timestampMs;
        conversations_[c.id] = c;
        db_.saveConversation(c);
        emit conversationUpdated(c);
    }

    FileTransfer transfer = db_.fileTransfer(message.fileTransferId);
    if (!transfer.id.isEmpty() && transfer.state == QStringLiteral("received")) return true;
    if (!transfer.id.isEmpty() && transfer.state == QStringLiteral("cancelled")) return true;
    if (transfer.id.isEmpty()) {
        transfer.id = message.fileTransferId;
        transfer.messageId = message.id;
        transfer.conversationId = message.conversationId;
        transfer.senderId = message.senderId;
        transfer.direction = FileTransferDirection::Incoming;
        transfer.fileName = safeIncomingFileName(message.fileName);
        transfer.mimeType = message.fileMimeType.left(128);
        transfer.fileSize = message.fileSize;
        transfer.sha256 = message.fileSha256;
        transfer.chunkSize = FileChunkSize;
        transfer.totalChunks = message.fileChunkCount;
        transfer.localPath = incomingFilePath(transfer.fileName, transfer.id, true);
        transfer.state = QStringLiteral("receiving");
        transfer.createdAtMs = message.timestampMs;
        transfer.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        if (transfer.localPath.isEmpty()) return false;
        db_.saveFileTransfer(transfer);
    } else if (transfer.messageId != message.id || transfer.senderId != message.senderId ||
               transfer.conversationId != message.conversationId || transfer.fileSize != message.fileSize ||
               transfer.sha256 != message.fileSha256 || transfer.totalChunks != message.fileChunkCount) {
        return false;
    }

    const QString tombstoneSender = db_.messageTombstoneSender(message.id);
    if ((tombstoneSender.isEmpty() || tombstoneSender != message.senderId) && !db_.hasMessage(message.id)) {
        db_.saveMessage(message, QStringLiteral("received"));
        db_.incrementConversationUnread(message.conversationId);
        emit conversationLocalStateChanged(message.conversationId);
        emit messageAdded(db_.messageById(message.id));
    }

    if (transfer.fileSize == 0) {
        QFile empty(transfer.localPath);
        if (empty.open(QIODevice::WriteOnly)) empty.close();
        finalizeIncomingFile(transfer);
    }
    emit fileTransferUpdated(transfer.id);
    return true;
}

bool ConversationManager::handleFileChunk(const Message &message, const Peer &sender) {
    if (message.fileTransferId.isEmpty() || message.targetMessageId.isEmpty() ||
        message.fileChunkIndex < 0 || message.fileChunkCount <= 0 || message.fileChunkCount > MaxFileChunks ||
        message.fileSize <= 0 || message.fileSize > MaxFileBytes ||
        message.fileSha256.size() != QCryptographicHash::hashLength(QCryptographicHash::Sha256) ||
        message.fileChunkIndex >= message.fileChunkCount) return false;
    if (db_.messageTombstoneSender(message.targetMessageId) == message.senderId) return true;

    FileTransfer transfer = db_.fileTransfer(message.fileTransferId);
    if (!transfer.id.isEmpty() && transfer.state == QStringLiteral("received")) return true;
    if (!transfer.id.isEmpty() && transfer.state == QStringLiteral("cancelled")) return true;
    if (transfer.id.isEmpty()) {
        Message synthetic = message;
        synthetic.id = message.targetMessageId;
        synthetic.kind = QStringLiteral("file");
        synthetic.fileChunkData.clear();
        synthetic.fileChunkIndex = -1;
        if (!handleFileOffer(synthetic, sender)) return false;
        transfer = db_.fileTransfer(message.fileTransferId);
    }
    if (transfer.id.isEmpty() || transfer.direction != FileTransferDirection::Incoming ||
        transfer.senderId != message.senderId || transfer.conversationId != message.conversationId ||
        transfer.messageId != message.targetMessageId || transfer.fileSize != message.fileSize ||
        transfer.sha256 != message.fileSha256 || transfer.totalChunks != message.fileChunkCount) return false;

    const qint64 offset = static_cast<qint64>(message.fileChunkIndex) * transfer.chunkSize;
    const qint64 expected = qMin<qint64>(transfer.chunkSize, transfer.fileSize - offset);
    if (expected <= 0 || message.fileChunkData.size() != expected) return false;

    if (!db_.fileChunkReceived(transfer.id, message.fileChunkIndex)) {
        QFile part(transfer.localPath);
        if (!part.open(QIODevice::ReadWrite)) return false;
        if (!part.seek(offset) || part.write(message.fileChunkData) != message.fileChunkData.size()) return false;
        part.flush();
        db_.markFileChunkReceived(transfer.id, message.fileChunkIndex, message.id);
        db_.updateFileTransferState(transfer.id, QStringLiteral("receiving"));
        emit fileTransferUpdated(transfer.id);
    }

    if (db_.receivedFileChunkCount(transfer.id) >= transfer.totalChunks) {
        transfer = db_.fileTransfer(transfer.id);
        finalizeIncomingFile(transfer);
    }
    return true;
}

bool ConversationManager::finalizeIncomingFile(const FileTransfer &transfer) {
    if (transfer.id.isEmpty() || transfer.localPath.isEmpty()) return false;
    if (transfer.state == QStringLiteral("received")) return true;
    QFile file(transfer.localPath);
    if (!file.open(QIODevice::ReadOnly)) return false;
    if (file.size() != transfer.fileSize) {
        file.close();
        db_.updateFileTransferState(transfer.id, QStringLiteral("failed"));
        emit fileTransferUpdated(transfer.id);
        return false;
    }
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&file)) return false;
    const QByteArray actual = hasher.result();
    file.close();
    if (actual != transfer.sha256) {
        db_.updateFileTransferState(transfer.id, QStringLiteral("failed-hash"));
        emit fileTransferUpdated(transfer.id);
        emit protocolError(QStringLiteral("File %1: verifica SHA-256 fallita").arg(transfer.fileName));
        return false;
    }
    const QString finalPath = incomingFilePath(transfer.fileName, transfer.id, false);
    if (finalPath.isEmpty()) return false;
    if (!QFile::rename(transfer.localPath, finalPath)) {
        QFile::remove(finalPath);
        if (!QFile::copy(transfer.localPath, finalPath)) return false;
        QFile::remove(transfer.localPath);
    }
    db_.updateFileTransferState(transfer.id, QStringLiteral("received"), finalPath);
    emit fileTransferUpdated(transfer.id);
    emit deliveryInfo(transfer.messageId, QStringLiteral("File ricevuto: %1").arg(finalPath));
    return true;
}

void ConversationManager::updateOutgoingFileState(const QString &transferId) {
    if (transferId.isEmpty()) return;
    const FileTransfer transfer = db_.fileTransfer(transferId);
    if (transfer.id.isEmpty() || transfer.direction != FileTransferDirection::Outgoing) return;
    if (transfer.state == QStringLiteral("cancelled") || transfer.state == QStringLiteral("failed") ||
        transfer.state == QStringLiteral("failed-hash")) return;
    const int total = db_.totalFileChunkDeliveryCount(transferId);
    const int delivered = db_.deliveredFileChunkDeliveryCount(transferId);
    const QString nextState = total > 0 && delivered >= total ? QStringLiteral("sent") : QStringLiteral("sending");
    if (transfer.state != nextState) {
        db_.updateFileTransferState(transferId, nextState);
        if (nextState == QStringLiteral("sent"))
            emit deliveryInfo(transfer.messageId, QStringLiteral("File consegnato: %1").arg(transfer.fileName));
    }
    emit fileTransferUpdated(transferId);
}

bool ConversationManager::changeUsername(const QString &username) {
    QString next = username.trimmed();
    next.replace('\n', ' ');
    next.replace('\r', ' ');
    next = next.simplified();
    if (next.isEmpty() || next.size() > 48 || next == identity_.username) return false;

    identity_.username = next;
    db_.saveIdentity(identity_);
    transports_.setIdentity(identity_);
    emit localUsernameChanged(identity_.username);
    QTimer::singleShot(0, this, &ConversationManager::broadcastIdentity);
    return true;
}

TransportPolicy ConversationManager::onlyPolicy(TransportType type) {
    switch (type) {
    case TransportType::Bluetooth: return TransportPolicy::BluetoothOnly;
    case TransportType::Lan: return TransportPolicy::LanOnly;
    case TransportType::Internet: return TransportPolicy::InternetOnly;
    }
    return TransportPolicy::Auto;
}

void ConversationManager::onBytes(TransportType type, const QString &transportPeerKey, const QByteArray &bytes) {
    const QString key = QString::number(static_cast<int>(type)) + '|' + transportPeerKey;
    auto &buffer = receiveBuffers_[key];
    buffer.append(bytes);
    for (const auto &object : protocol::consume(buffer)) handleObject(type, transportPeerKey, object);
}

void ConversationManager::acknowledgeMessage(const Message &message, const Peer &sender) {
    const QJsonObject ackObject = protocol::ack(message.id, identity_);
    QString ackRoute;
    if (!sendObjectToPeer(sender, ackObject, TransportPolicy::Auto, &ackRoute)) {
        queueOutbound(sender.userId, ackObject, TransportPolicy::Auto, QStringLiteral("ack"), message.id,
                      QDateTime::currentMSecsSinceEpoch() + 2000);
        emit deliveryInfo(message.id, QCoreApplication::translate("EChat", "ACK accodato: nessuna route verso %1").arg(sender.username));
    }
}

bool ConversationManager::applyGroupUpdate(const Message &message, const Peer &sender) {
    if (message.conversationType != ConversationType::Group ||
        message.conversationId.isEmpty() || message.conversationMembers.isEmpty() ||
        !message.conversationMembers.contains(sender.userId) ||
        !message.conversationMembers.contains(identity_.userId)) return false;

    Conversation c;
    if (conversations_.contains(message.conversationId)) {
        c = conversations_.value(message.conversationId);
        if (c.type != ConversationType::Group || !c.memberIds.contains(sender.userId)) return false;
    } else {
        c.id = message.conversationId;
        c.type = ConversationType::Group;
        c.name = message.conversationName.trimmed().isEmpty() ? QStringLiteral("Gruppo EChat")
                                                               : message.conversationName.trimmed().left(80);
    }

    QSet<QString> members;
    for (const auto &id : c.memberIds) members.insert(id);
    for (const auto &id : message.conversationMembers) if (!id.isEmpty()) members.insert(id);
    members.insert(identity_.userId);
    members.insert(sender.userId);
    c.memberIds = members.values();
    std::sort(c.memberIds.begin(), c.memberIds.end());

    if (message.timestampMs >= c.updatedAtMs) {
        const QString nextName = message.conversationName.trimmed();
        if (!nextName.isEmpty()) c.name = nextName.left(80);
        c.updatedAtMs = message.timestampMs;
    }

    conversations_[c.id] = c;
    db_.saveConversation(c);
    emit conversationUpdated(c);
    return true;
}

void ConversationManager::handleObject(TransportType type, const QString &transportPeerKey, const QJsonObject &object) {
    const QString kind = object.value("type").toString();

    if (kind == "relay") {
        handleRelay(type, transportPeerKey, object);
        return;
    }
    if (kind == "mesh-announce") {
        handleMeshAnnounce(type, transportPeerKey, object);
        return;
    }
    if (kind == "hello") {
        const QString userId = object.value("userId").toString();
        if (userId.isEmpty() || userId == identity_.userId) return;
        if (!peers_.updateFromHello(transportPeerKey, type, object)) return;
        ensureDirectConversation(userId);
        QTimer::singleShot(0, this, &ConversationManager::broadcastIdentity);
        return;
    }
    if (kind == "ack") {
        const QString from = object.value("senderId").toString();
        const QString messageId = object.value("messageId").toString();
        if (from.isEmpty() || messageId.isEmpty() || !peers_.hasPeer(from)) return;
        if (!protocol::verifyAck(object, peers_.peer(from).signingPublicKey)) {
            emit protocolError(QCoreApplication::translate("EChat", "ACK con firma Ed25519 non valida da %1").arg(from));
            return;
        }
        db_.updateDelivery(messageId, from, QStringLiteral("delivered"));
        db_.deleteOutboxFor(messageId, from, QStringLiteral("message"));
        db_.deleteOutboxFor(messageId, from, QStringLiteral("read-receipt"));
        const QString transferId = db_.fileTransferForChunkMessage(messageId);
        if (!transferId.isEmpty()) {
            updateOutgoingFileState(transferId);
        } else {
            emit deliveryInfo(messageId, QCoreApplication::translate("EChat", "consegnato a %1").arg(peers_.peer(from).username));
        }
        emit reliabilityStateChanged();
        return;
    }
    if (kind != "message" && kind != "read-receipt") return;

    EncryptedEnvelope e;
    e.cryptoVersion = object.value("cryptoVersion").toInt();
    e.messageId = object.value("messageId").toString();
    e.conversationId = object.value("conversationId").toString();
    e.senderId = object.value("senderId").toString();
    e.recipientId = object.value("recipientId").toString();
    e.ephemeralPublicKey = QByteArray::fromBase64(object.value("ephemeralPublicKey").toString().toLatin1());
    e.nonce = QByteArray::fromBase64(object.value("nonce").toString().toLatin1());
    e.cipherText = QByteArray::fromBase64(object.value("cipherText").toString().toLatin1());
    e.signature = QByteArray::fromBase64(object.value("signature").toString().toLatin1());
    if (e.recipientId != identity_.userId || !peers_.hasPeer(e.senderId)) return;

    const Peer sender = peers_.peer(e.senderId);
    Message message;
    if (!crypto_.decryptFrom(e, identity_, sender, message)) {
        emit protocolError(QCoreApplication::translate("EChat", "Messaggio E2EE v2 non autenticabile da %1").arg(sender.username));
        return;
    }
    if (message.id != e.messageId || message.conversationId != e.conversationId || message.senderId != e.senderId) return;

    if (kind == "read-receipt") {
        if (message.kind != QStringLiteral("read-receipt") || message.targetMessageId.isEmpty() ||
            message.id != protocol::readReceiptId(message.targetMessageId, message.senderId)) return;
        const auto original = db_.messageById(message.targetMessageId);
        if (original.id.isEmpty() || original.senderId != identity_.userId || original.kind != QStringLiteral("text") ||
            original.conversationId != message.conversationId) return;
        if (!db_.markDeliveryRead(original.id, message.senderId)) return;
        db_.deleteOutboxFor(original.id, message.senderId, QStringLiteral("message"));
        emit messageUpdated(original);
        emit reliabilityStateChanged();
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind == QStringLiteral("delete")) {
        if (message.targetMessageId.isEmpty()) return;
        const Message target = db_.messageById(message.targetMessageId);
        if (!target.id.isEmpty() && (target.senderId != message.senderId || target.conversationId != message.conversationId)) {
            emit protocolError(QCoreApplication::translate("EChat", "Eliminazione rifiutata: %1 non e' l'autore del messaggio").arg(sender.username));
            return;
        }
        const QString tombstoneSender = db_.messageTombstoneSender(message.targetMessageId);
        if (!tombstoneSender.isEmpty() && tombstoneSender != message.senderId) return;

        db_.saveMessageTombstone(message.targetMessageId, message.senderId,
                                 message.conversationId, message.timestampMs);
        const FileTransfer transfer = db_.fileTransferForMessage(message.targetMessageId);
        if (!transfer.id.isEmpty() && transfer.direction == FileTransferDirection::Incoming &&
            transfer.state != QStringLiteral("received")) {
            if (!transfer.localPath.isEmpty()) QFile::remove(transfer.localPath);
            db_.cancelFileTransferQueues(transfer.id);
            emit fileTransferUpdated(transfer.id);
        }
        if (!target.id.isEmpty()) db_.deleteMessage(message.targetMessageId);
        emit messageRemoved(message.conversationId, message.targetMessageId);
        emit reliabilityStateChanged();
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind == QStringLiteral("edit")) {
        if (message.targetMessageId.isEmpty() || message.text.trimmed().isEmpty()) return;

        const QString tombstoneSender = db_.messageTombstoneSender(message.targetMessageId);
        if (!tombstoneSender.isEmpty()) {
            if (tombstoneSender != message.senderId)
                emit protocolError(QStringLiteral("Modifica rifiutata: autore non valido"));
            else
                acknowledgeMessage(message, sender);
            return;
        }

        const Message target = db_.messageById(message.targetMessageId);
        if (!target.id.isEmpty() &&
            (target.senderId != message.senderId || target.conversationId != message.conversationId)) {
            emit protocolError(QStringLiteral("Modifica rifiutata: %1 non e' l'autore del messaggio").arg(sender.username));
            return;
        }

        const qint64 editedAt = message.editedAtMs > 0 ? message.editedAtMs : message.timestampMs;
        db_.saveMessageEdit(message.targetMessageId, message.senderId, message.conversationId,
                            message.text, editedAt);
        if (!target.id.isEmpty() &&
            db_.applyStoredMessageEdit(message.targetMessageId, message.senderId, message.conversationId)) {
            emit messageUpdated(db_.messageById(message.targetMessageId));
        }
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind == QStringLiteral("file")) {
        if (!handleFileOffer(message, sender)) {
            emit protocolError(QStringLiteral("File rifiutato da %1: metadati non validi").arg(sender.username));
            return;
        }
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind == QStringLiteral("file-chunk")) {
        if (!handleFileChunk(message, sender)) {
            emit protocolError(QStringLiteral("Chunk file rifiutato da %1").arg(sender.username));
            return;
        }
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind == QStringLiteral("group-update")) {
        if (!applyGroupUpdate(message, sender)) {
            emit protocolError(QCoreApplication::translate("EChat", "Aggiornamento gruppo rifiutato da %1").arg(sender.username));
            return;
        }
        acknowledgeMessage(message, sender);
        return;
    }

    if (message.kind != QStringLiteral("text")) {
        emit protocolError(QCoreApplication::translate("EChat", "Tipo messaggio EChat sconosciuto: %1").arg(message.kind));
        return;
    }

    if (!conversations_.contains(message.conversationId)) {
        Conversation c;
        c.id = message.conversationId;
        c.type = message.conversationType;
        c.name = message.conversationType == ConversationType::Group ? message.conversationName : sender.username;
        c.memberIds = message.conversationMembers;
        if (c.memberIds.isEmpty()) c.memberIds = {identity_.userId, sender.userId};
        if (c.type == ConversationType::Group) c.updatedAtMs = message.timestampMs;
        conversations_[c.id] = c;
        db_.saveConversation(c);
        emit conversationUpdated(c);
    }

    const QString tombstoneSender = db_.messageTombstoneSender(message.id);
    if (tombstoneSender.isEmpty() || tombstoneSender != message.senderId) {
        if (!db_.hasMessage(message.id)) {
            db_.saveMessage(message, QStringLiteral("received-unviewed"));
            db_.applyStoredMessageEdit(message.id, message.senderId, message.conversationId);
            db_.incrementConversationUnread(message.conversationId);
            emit conversationLocalStateChanged(message.conversationId);
            emit messageAdded(db_.messageById(message.id));
        }
    }

    acknowledgeMessage(message, sender);
}

bool ConversationManager::floodRelay(QJsonObject relay, TransportPolicy policy, const QString &excludePeerId) {
    int sent = 0;
    const QByteArray wire = protocol::frame(relay);
    for (const auto &neighbor : peers_.peers()) {
        if (neighbor.userId == identity_.userId || neighbor.userId == excludePeerId) continue;
        if (!neighbor.connectivity.meshCapable) continue;
        if (transports_.candidates(neighbor, policy).isEmpty()) continue;
        if (transports_.send(neighbor, wire, policy)) ++sent;
    }
    return sent > 0;
}

bool ConversationManager::forwardRelay(const QJsonObject &relay, TransportPolicy policy, const QString &excludePeerId) {
    const QString targetId = relay.value("targetId").toString();
    const QByteArray wire = protocol::frame(relay);
    if (peers_.hasPeer(targetId)) {
        const Peer target = peers_.peer(targetId);
        if (!transports_.candidates(target, policy).isEmpty() && transports_.send(target, wire, policy)) return true;
    }
    if (relay.value("ttl").toInt(-1) <= 0) return false;
    return floodRelay(relay, policy, excludePeerId);
}

void ConversationManager::queueRelaySpool(const QJsonObject &relay, TransportPolicy policy) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 created = static_cast<qint64>(relay.value("createdAtMs").toDouble());
    const qint64 expires = created > 0 ? created + RelaySpoolLifetimeMs : now + RelaySpoolLifetimeMs;
    if (expires <= now) return;

    RelaySpoolEntry e;
    e.packetId = relay.value("packetId").toString();
    e.targetId = relay.value("targetId").toString();
    e.payload = QJsonDocument(relay).toJson(QJsonDocument::Compact);
    e.policy = policy;
    e.createdAtMs = created > 0 ? created : now;
    e.nextAttemptMs = now + 2000;
    e.expiresAtMs = expires;
    e.attempts = 0;
    if (e.packetId.isEmpty() || e.targetId.isEmpty()) return;
    db_.saveRelaySpool(e);
    db_.trimRelaySpool(RelaySpoolMaxEntries);
    emit reliabilityStateChanged();
}

void ConversationManager::handleRelay(TransportType type, const QString &transportPeerKey, const QJsonObject &object) {
    QJsonObject inner;
    if (!protocol::verifyRelay(object, &inner)) {
        emit protocolError(QCoreApplication::translate("EChat", "Relay P2P rifiutato: firma/header non validi"));
        return;
    }

    const QString packetId = object.value("packetId").toString();
    const QString targetId = object.value("targetId").toString();
    const QString originId = object.value("originId").toString();
    const int ttl = object.value("ttl").toInt(-1);
    const int policyInt = object.value("policy").toInt(static_cast<int>(TransportPolicy::Auto));
    const QJsonObject originHello = object.value("originHello").toObject();
    if (!markPacketSeen(packetId)) return;

    if (originId != identity_.userId) peers_.updateIdentityFromHello(originHello);

    if (targetId == identity_.userId) {
        handleObject(type, transportPeerKey, inner);
        return;
    }

    QJsonObject forwarded = object;
    forwarded["ttl"] = ttl > 0 ? ttl - 1 : 0;
    const QString previousPeer = peers_.peerIdForTransportKey(type, transportPeerKey);
    const auto policy = static_cast<TransportPolicy>(policyInt);
    if (!forwardRelay(forwarded, policy, previousPeer)) {
        queueRelaySpool(forwarded, policy);
    }
}

void ConversationManager::handleMeshAnnounce(TransportType type, const QString &transportPeerKey, const QJsonObject &object) {
    const QString packetId = object.value("packetId").toString();
    const int ttl = object.value("ttl").toInt(-1);
    const QJsonObject hello = object.value("hello").toObject();
    if (packetId.isEmpty() || ttl < 0 || ttl > 8 || hello.isEmpty()) return;
    if (!markPacketSeen(packetId)) return;

    const QString announcedId = hello.value("userId").toString();
    const QString originId = object.value("originId").toString();
    if (announcedId.isEmpty() || originId != announcedId || !protocol::verifyHello(hello)) return;
    if (announcedId != identity_.userId) peers_.updateIdentityFromHello(hello);

    if (ttl == 0) return;
    QJsonObject forwarded = object;
    forwarded["ttl"] = ttl - 1;
    const QString previousPeer = peers_.peerIdForTransportKey(type, transportPeerKey);
    const QByteArray wire = protocol::frame(forwarded);
    for (const auto &neighbor : peers_.peers()) {
        if (neighbor.userId == identity_.userId || neighbor.userId == previousPeer) continue;
        if (transports_.candidates(neighbor, TransportPolicy::Auto).isEmpty()) continue;
        transports_.send(neighbor, wire, TransportPolicy::Auto);
    }
}

void ConversationManager::broadcastIdentity() {
    QJsonObject announce = makeMeshAnnounce(identity_);
    const QString packetId = announce.value("packetId").toString();
    markPacketSeen(packetId);
    const QByteArray wire = protocol::frame(announce);
    for (const auto &neighbor : peers_.peers()) {
        if (neighbor.userId == identity_.userId) continue;
        if (transports_.candidates(neighbor, TransportPolicy::Auto).isEmpty()) continue;
        transports_.send(neighbor, wire, TransportPolicy::Auto);
    }
}

void ConversationManager::materializePendingPeerDeliveries(const QString &peerId) {
    if (!peers_.hasPeer(peerId)) return;
    const Peer recipient = peers_.peer(peerId);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto &messageId : db_.pendingPeerMessageIds(peerId, identity_.userId)) {
        Message m = db_.messageById(messageId);
        if (m.id.isEmpty() || !conversations_.contains(m.conversationId)) continue;
        const Conversation c = conversations_.value(m.conversationId);
        m.conversationType = c.type;
        m.conversationName = c.name;
        m.conversationMembers = c.memberIds;
        try {
            const TransportPolicy effective = m.kind == QStringLiteral("file")
                ? filePolicyForPeer(recipient, TransportPolicy::Auto)
                : TransportPolicy::Auto;
            const QJsonObject object = protocol::encryptedMessage(crypto_.encryptFor(m, identity_, recipient));
            queueOutbound(peerId, object, effective, QStringLiteral("message"), m.id, now);
            db_.updateDelivery(m.id, peerId, QStringLiteral("pending-retry"));
            if (m.kind == QStringLiteral("file")) {
                const FileTransfer transfer = db_.fileTransferForMessage(m.id);
                if (!transfer.id.isEmpty()) {
                    if (!queueFileChunksForPeer(transfer, c, recipient, TransportPolicy::Auto, now)) {
                        db_.updateFileTransferState(transfer.id, QStringLiteral("failed"));
                        emit protocolError(QStringLiteral("Impossibile materializzare i chunk del file %1 per %2")
                                               .arg(transfer.fileName, recipient.username));
                    } else if (transfer.fileSize > 0) {
                        db_.updateFileTransferState(transfer.id, QStringLiteral("sending"));
                    }
                    emit fileTransferUpdated(transfer.id);
                }
            }
        } catch (const std::exception &e) {
            db_.updateDelivery(m.id, peerId, QStringLiteral("crypto-error"));
            emit protocolError(QString::fromUtf8(e.what()));
        }
    }
}

bool ConversationManager::adoptPolicyForQueuedMessages(const QString &conversationId,
                                                        TransportPolicy policy, qint64 nowMs) {
    if (conversationId.isEmpty()) return false;
    bool changed = false;
    for (const auto &entry : db_.outboxEntries()) {
        // ACKs use Auto deliberately; only encrypted message/control envelopes
        // inherit the conversation's newly selected transport policy.
        if (entry.kind != QStringLiteral("message") && entry.kind != QStringLiteral("read-receipt")) continue;
        const QJsonObject object = objectFromBytes(entry.payload);
        if (object.isEmpty() || (object.value("type").toString() != QStringLiteral("message") &&
            object.value("type").toString() != QStringLiteral("read-receipt"))) continue;
        if (object.value("conversationId").toString() != conversationId) continue;
        TransportPolicy effective = policy;
        const bool filePayload = !db_.fileTransferForChunkMessage(entry.logicalId).isEmpty() ||
                                 !db_.fileTransferForMessage(entry.logicalId).id.isEmpty();
        if (filePayload && peers_.hasPeer(entry.targetId))
            effective = filePolicyForPeer(peers_.peer(entry.targetId), policy);
        db_.updateOutboxPolicy(entry.id, effective, nowMs, 0);
        changed = true;
    }
    return changed;
}

void ConversationManager::retryQueuedMessages(const QString &conversationId, TransportPolicy policy) {
    if (!conversations_.contains(conversationId)) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!adoptPolicyForQueuedMessages(conversationId, policy, now)) return;
    emit reliabilityStateChanged();
    // Run after the UI signal/ongoing send returns, avoiding nested retry loops.
    QTimer::singleShot(0, this, &ConversationManager::retryPersistentQueues);
}

void ConversationManager::wakeNewlyReachablePeers() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto &peer : peers_.peers()) {
        if (peer.userId == identity_.userId) continue;
        const auto routes = transports_.routesFor(peer);
        const int mask = (routes.bluetooth ? 1 : 0) | (routes.lan ? 2 : 0) | (routes.internet ? 4 : 0);
        const int gained = mask & ~previousRouteMasks_.value(peer.userId, 0);
        previousRouteMasks_.insert(peer.userId, mask);
        if (gained & 1) db_.wakeOutboxForRoute(peer.userId, TransportType::Bluetooth, now);
        if (gained & 2) db_.wakeOutboxForRoute(peer.userId, TransportType::Lan, now);
        if (gained & 4) db_.wakeOutboxForRoute(peer.userId, TransportType::Internet, now);
    }
}

void ConversationManager::retryPersistentQueues() {
    if (retrying_) return;
    retrying_ = true;
    wakeNewlyReachablePeers();
    retryOutbox();
    retryRelaySpool();
    retrying_ = false;
}

void ConversationManager::retryOutbox() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto &entry : db_.dueOutbox(now, RetryBatchSize)) {
        if (!readReceiptsEnabled_ && entry.kind == QStringLiteral("read-receipt")) { db_.deleteOutbox(entry.id); continue; }
        if (entry.expiresAtMs <= now) {
            if (entry.kind == QStringLiteral("message")) {
                db_.updateDelivery(entry.logicalId, entry.targetId, QStringLiteral("expired"));
                const QString transferId = db_.fileTransferForChunkMessage(entry.logicalId);
                if (!transferId.isEmpty()) {
                    db_.updateFileTransferState(transferId, QStringLiteral("failed"));
                    emit fileTransferUpdated(transferId);
                }
                emit deliveryInfo(entry.logicalId, QCoreApplication::translate("EChat", "consegna scaduta verso %1").arg(entry.targetId));
            }
            db_.deleteOutbox(entry.id);
            emit reliabilityStateChanged();
            continue;
        }
        if (!peers_.hasPeer(entry.targetId)) {
            db_.updateOutboxRetry(entry.id, now + retryDelayMs(entry.attempts, false), entry.attempts + 1);
            continue;
        }
        const QJsonObject object = objectFromBytes(entry.payload);
        if (object.isEmpty()) {
            db_.deleteOutbox(entry.id);
            emit reliabilityStateChanged();
            continue;
        }

        QString route;
        const Peer peer = peers_.peer(entry.targetId);
        // A successful socket write is not delivery. On alternate Auto retries,
        // try/reconnect known Bluetooth first even if a stale LAN still looks live.
        const auto retryPolicy = entry.policy == TransportPolicy::Auto && entry.attempts % 2 == 1 &&
            peer.connectivity.bluetoothCapable && (!peer.bluetoothAddress.isEmpty() || !peer.bluetoothHintAddress.isEmpty())
            ? TransportPolicy::PreferBluetooth : entry.policy;
        const bool sent = sendObjectToPeer(peer, object, retryPolicy, &route);
        const int attempts = entry.attempts + 1;
        if (sent) {
            if (entry.kind == QStringLiteral("ack")) {
                db_.deleteOutbox(entry.id);
                emit reliabilityStateChanged();
            } else {
                db_.updateDelivery(entry.logicalId, entry.targetId, QStringLiteral("sent"), route);
                db_.updateOutboxRetry(entry.id, now + retryDelayMs(attempts, true), attempts);
                emit deliveryInfo(entry.logicalId, QCoreApplication::translate("EChat", "ritentato via %1 · attesa ACK").arg(route));
            }
        } else {
            if (entry.kind == QStringLiteral("message"))
                db_.updateDelivery(entry.logicalId, entry.targetId, QStringLiteral("pending-retry"));
            db_.updateOutboxRetry(entry.id, now + retryDelayMs(attempts, false), attempts);
        }
    }
}

void ConversationManager::retryRelaySpool() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const auto &entry : db_.dueRelaySpool(now, RetryBatchSize)) {
        if (entry.expiresAtMs <= now) {
            db_.deleteRelaySpool(entry.packetId);
            emit reliabilityStateChanged();
            continue;
        }
        const QJsonObject relay = objectFromBytes(entry.payload);
        if (relay.isEmpty() || !protocol::verifyRelay(relay, nullptr)) {
            db_.deleteRelaySpool(entry.packetId);
            emit reliabilityStateChanged();
            continue;
        }
        if (forwardRelay(relay, entry.policy)) {
            db_.deleteRelaySpool(entry.packetId);
            emit reliabilityStateChanged();
        } else {
            const int attempts = entry.attempts + 1;
            db_.updateRelaySpoolRetry(entry.packetId, now + retryDelayMs(attempts, false), attempts);
        }
    }
}

bool ConversationManager::markPacketSeen(const QString &packetId) {
    if (packetId.isEmpty()) return false;
    cleanupSeenPackets();
    if (seenPackets_.contains(packetId)) return false;
    seenPackets_.insert(packetId, QDateTime::currentMSecsSinceEpoch());
    return true;
}

void ConversationManager::cleanupSeenPackets() {
    if (seenPackets_.size() < 256) return;
    const qint64 cutoff = QDateTime::currentMSecsSinceEpoch() - SeenPacketLifetimeMs;
    for (auto it = seenPackets_.begin(); it != seenPackets_.end();) {
        if (it.value() < cutoff) it = seenPackets_.erase(it);
        else ++it;
    }
}

} // namespace ec
