#pragma once

#include <QList>
#include <QSqlDatabase>
#include <QStringList>
#include "core/Types.h"

namespace ec {

class Database {
public:
    explicit Database(const QString &path);
    ~Database();

    void migrate();
    bool hasIdentity() const;
    LocalIdentity loadIdentity() const;
    void saveIdentity(const LocalIdentity &identity);

    void upsertPeer(const Peer &peer);
    QList<Peer> peers() const;
    void saveConversation(const Conversation &conversation);
    QList<Conversation> conversations() const;
    void saveMessage(const Message &message, const QString &state);
    Message messageById(const QString &messageId) const;
    bool updateMessageText(const QString &messageId, const QString &senderId,
                           const QString &conversationId, const QString &text, qint64 editedAtMs);
    void saveMessageEdit(const QString &messageId, const QString &senderId,
                         const QString &conversationId, const QString &text, qint64 editedAtMs);
    bool applyStoredMessageEdit(const QString &messageId, const QString &senderId,
                                const QString &conversationId);
    void saveDelivery(const QString &messageId, const QString &recipientId,
                      const QString &state, const QString &transport = {});
    void updateDelivery(const QString &messageId, const QString &recipientId,
                        const QString &state, const QString &transport = {});
    QStringList deliveryStates(const QString &messageId) const;
    bool markDeliveryRead(const QString &messageId, const QString &recipientId);
    QStringList unviewedMessageIds(const QString &conversationId) const;
    void markIncomingViewed(const QString &messageId);
    QStringList pendingPeerMessageIds(const QString &recipientId, const QString &senderId) const;
    bool hasMessage(const QString &messageId) const;
    QList<Message> messages(const QString &conversationId) const;
    Message latestMessage(const QString &conversationId) const;
    qint64 lastMessageTimestamp(const QString &conversationId) const;

    void saveFileTransfer(const FileTransfer &transfer);
    FileTransfer fileTransfer(const QString &transferId) const;
    FileTransfer fileTransferForMessage(const QString &messageId) const;
    QList<FileTransfer> fileTransfers(const QString &conversationId, int limit = 20) const;
    void updateFileTransferState(const QString &transferId, const QString &state,
                                 const QString &localPath = {});
    void saveFileChunk(const QString &transferId, int chunkIndex, const QString &messageId, bool received);
    void markFileChunkReceived(const QString &transferId, int chunkIndex, const QString &messageId);
    bool fileChunkReceived(const QString &transferId, int chunkIndex) const;
    int receivedFileChunkCount(const QString &transferId) const;
    QString fileTransferForChunkMessage(const QString &messageId) const;
    QString fileChunkMessageId(const QString &transferId, int chunkIndex) const;
    int deliveredFileChunkCount(const QString &transferId) const;
    int totalFileChunkDeliveryCount(const QString &transferId) const;
    int deliveredFileChunkDeliveryCount(const QString &transferId) const;
    void cancelFileTransferQueues(const QString &transferId);

    bool conversationPinned(const QString &conversationId) const;
    void setConversationPinned(const QString &conversationId, bool pinned);
    int conversationUnreadCount(const QString &conversationId) const;
    void incrementConversationUnread(const QString &conversationId);
    void markConversationRead(const QString &conversationId, qint64 readAtMs);
    void markConversationUnread(const QString &conversationId);
    QString conversationDraft(const QString &conversationId) const;
    void setConversationDraft(const QString &conversationId, const QString &draft);

    void deleteMessage(const QString &messageId);
    void saveMessageTombstone(const QString &messageId, const QString &senderId,
                              const QString &conversationId, qint64 deletedAtMs);
    QString messageTombstoneSender(const QString &messageId) const;

    void saveOutbox(const OutboxEntry &entry);
    QList<OutboxEntry> dueOutbox(qint64 nowMs, int limit = 64) const;
    QList<OutboxEntry> outboxEntries() const;
    void wakeOutboxForRoute(const QString &targetId, TransportType route, qint64 nowMs);
    void updateOutboxRetry(const QString &id, qint64 nextAttemptMs, int attempts);
    void updateOutboxPolicy(const QString &id, TransportPolicy policy, qint64 nextAttemptMs, int attempts = 0);
    void deleteOutbox(const QString &id);
    void cancelReadReceipts();
    void deleteOutboxFor(const QString &logicalId, const QString &targetId, const QString &kind);
    int outboxCount() const;

    void saveRelaySpool(const RelaySpoolEntry &entry);
    QList<RelaySpoolEntry> dueRelaySpool(qint64 nowMs, int limit = 64) const;
    void updateRelaySpoolRetry(const QString &packetId, qint64 nextAttemptMs, int attempts);
    void deleteRelaySpool(const QString &packetId);
    int relaySpoolCount() const;
    void trimRelaySpool(int maxEntries);
    void deleteExpiredReliability(qint64 nowMs);

private:
    bool hasColumn(const QString &table, const QString &column) const;
    void addColumnIfMissing(const QString &table, const QString &column, const QString &definition);

    QString connectionName_;
    QSqlDatabase db_;
};

} // namespace ec
