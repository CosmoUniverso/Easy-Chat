#include "storage/Database.h"

#include <QJsonArray>
#include <QDateTime>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QtGlobal>
#include <stdexcept>

namespace ec {

static void execOrThrow(QSqlQuery &q, const QString &sql) {
    if (!q.exec(sql)) throw std::runtime_error(q.lastError().text().toStdString());
}

// A null QString binds as SQL NULL. Optional TEXT columns use empty strings.
static QString nonNullText(const QString &value) {
    return value.isNull() ? QStringLiteral("") : value;
}

Database::Database(const QString &path)
    : connectionName_(QStringLiteral("ec-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))) {
    db_ = QSqlDatabase::addDatabase("QSQLITE", connectionName_);
    db_.setDatabaseName(path);
    if (!db_.open()) throw std::runtime_error(db_.lastError().text().toStdString());
}

Database::~Database() {
    const QString name = connectionName_;
    db_.close();
    db_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(name);
}

bool Database::hasColumn(const QString &table, const QString &column) const {
    QSqlQuery q(db_);
    q.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table));
    while (q.next()) if (q.value(1).toString() == column) return true;
    return false;
}

void Database::addColumnIfMissing(const QString &table, const QString &column, const QString &definition) {
    if (hasColumn(table, column)) return;
    QSqlQuery q(db_);
    execOrThrow(q, QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3").arg(table, column, definition));
}

void Database::migrate() {
    QSqlQuery q(db_);
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS identity (id INTEGER PRIMARY KEY CHECK(id=1), user_id TEXT NOT NULL, username TEXT NOT NULL, public_key BLOB NOT NULL, secret_key BLOB NOT NULL, sign_public_key BLOB, sign_secret_key BLOB)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS peers (user_id TEXT PRIMARY KEY, username TEXT NOT NULL, public_key BLOB NOT NULL, sign_public_key BLOB, fingerprint TEXT, bluetooth_address TEXT, lan_host TEXT, lan_port INTEGER, relay_device_id TEXT)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS conversations (id TEXT PRIMARY KEY, type INTEGER NOT NULL, name TEXT, member_ids TEXT NOT NULL, updated_at_ms INTEGER NOT NULL DEFAULT 0)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS messages (id TEXT PRIMARY KEY, conversation_id TEXT NOT NULL, sender_id TEXT NOT NULL, text TEXT NOT NULL, timestamp_ms INTEGER NOT NULL, state TEXT NOT NULL, reply_to_message_id TEXT NOT NULL DEFAULT '', edited_at_ms INTEGER NOT NULL DEFAULT 0, kind TEXT NOT NULL DEFAULT 'text', file_transfer_id TEXT NOT NULL DEFAULT '', file_name TEXT NOT NULL DEFAULT '', file_mime_type TEXT NOT NULL DEFAULT '', file_size INTEGER NOT NULL DEFAULT 0, file_sha256 BLOB)");
    execOrThrow(q, "CREATE INDEX IF NOT EXISTS idx_messages_conversation_time ON messages(conversation_id,timestamp_ms)");
    execOrThrow(q, "CREATE INDEX IF NOT EXISTS idx_messages_pending_view ON messages(conversation_id,state,timestamp_ms)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS message_edits (message_id TEXT PRIMARY KEY, sender_id TEXT NOT NULL, conversation_id TEXT NOT NULL, text TEXT NOT NULL, edited_at_ms INTEGER NOT NULL)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS file_transfers (transfer_id TEXT PRIMARY KEY, message_id TEXT NOT NULL, conversation_id TEXT NOT NULL, sender_id TEXT NOT NULL, direction INTEGER NOT NULL, file_name TEXT NOT NULL, mime_type TEXT NOT NULL DEFAULT '', file_size INTEGER NOT NULL, sha256 BLOB NOT NULL, chunk_size INTEGER NOT NULL, total_chunks INTEGER NOT NULL, local_path TEXT NOT NULL DEFAULT '', state TEXT NOT NULL, created_at_ms INTEGER NOT NULL, updated_at_ms INTEGER NOT NULL)");
    execOrThrow(q, "CREATE INDEX IF NOT EXISTS idx_file_transfers_message ON file_transfers(message_id)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS file_chunks (transfer_id TEXT NOT NULL, chunk_index INTEGER NOT NULL, message_id TEXT NOT NULL, received INTEGER NOT NULL DEFAULT 0, PRIMARY KEY(transfer_id,chunk_index))");
    execOrThrow(q, "CREATE UNIQUE INDEX IF NOT EXISTS idx_file_chunks_message ON file_chunks(message_id)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS conversation_state (conversation_id TEXT PRIMARY KEY, pinned INTEGER NOT NULL DEFAULT 0, unread_count INTEGER NOT NULL DEFAULT 0, draft TEXT NOT NULL DEFAULT '', last_read_ms INTEGER NOT NULL DEFAULT 0)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS message_tombstones (message_id TEXT PRIMARY KEY, sender_id TEXT NOT NULL, conversation_id TEXT NOT NULL, deleted_at_ms INTEGER NOT NULL)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS deliveries (message_id TEXT NOT NULL, recipient_id TEXT NOT NULL, state TEXT NOT NULL, transport TEXT, PRIMARY KEY(message_id, recipient_id))");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS outbox (id TEXT PRIMARY KEY, target_id TEXT NOT NULL, payload BLOB NOT NULL, policy INTEGER NOT NULL, kind TEXT NOT NULL, logical_id TEXT NOT NULL, created_at_ms INTEGER NOT NULL, next_attempt_ms INTEGER NOT NULL, expires_at_ms INTEGER NOT NULL, attempts INTEGER NOT NULL DEFAULT 0)");
    execOrThrow(q, "CREATE INDEX IF NOT EXISTS idx_outbox_due ON outbox(next_attempt_ms)");
    execOrThrow(q, "CREATE TABLE IF NOT EXISTS relay_spool (packet_id TEXT PRIMARY KEY, target_id TEXT NOT NULL, payload BLOB NOT NULL, policy INTEGER NOT NULL, created_at_ms INTEGER NOT NULL, next_attempt_ms INTEGER NOT NULL, expires_at_ms INTEGER NOT NULL, attempts INTEGER NOT NULL DEFAULT 0)");
    execOrThrow(q, "CREATE INDEX IF NOT EXISTS idx_relay_spool_due ON relay_spool(next_attempt_ms)");
    addColumnIfMissing("identity", "sign_public_key", "BLOB");
    addColumnIfMissing("identity", "sign_secret_key", "BLOB");
    addColumnIfMissing("peers", "sign_public_key", "BLOB");
    addColumnIfMissing("peers", "fingerprint", "TEXT");
    addColumnIfMissing("peers", "bluetooth_hint_address", "TEXT");
    addColumnIfMissing("conversations", "updated_at_ms", "INTEGER NOT NULL DEFAULT 0");
    addColumnIfMissing("messages", "reply_to_message_id", "TEXT NOT NULL DEFAULT ''");
    addColumnIfMissing("messages", "edited_at_ms", "INTEGER NOT NULL DEFAULT 0");
    addColumnIfMissing("messages", "kind", "TEXT NOT NULL DEFAULT 'text'");
    addColumnIfMissing("messages", "file_transfer_id", "TEXT NOT NULL DEFAULT ''");
    addColumnIfMissing("messages", "file_name", "TEXT NOT NULL DEFAULT ''");
    addColumnIfMissing("messages", "file_mime_type", "TEXT NOT NULL DEFAULT ''");
    addColumnIfMissing("messages", "file_size", "INTEGER NOT NULL DEFAULT 0");
    addColumnIfMissing("messages", "file_sha256", "BLOB");
}

bool Database::hasIdentity() const {
    QSqlQuery q(db_); q.exec("SELECT 1 FROM identity WHERE id=1"); return q.next();
}

LocalIdentity Database::loadIdentity() const {
    QSqlQuery q(db_);
    q.exec("SELECT user_id,username,public_key,secret_key,sign_public_key,sign_secret_key FROM identity WHERE id=1");
    if (!q.next()) return {};
    LocalIdentity i;
    i.userId=q.value(0).toString(); i.username=q.value(1).toString();
    i.kxPublicKey=q.value(2).toByteArray(); i.kxSecretKey=q.value(3).toByteArray();
    i.signingPublicKey=q.value(4).toByteArray(); i.signingSecretKey=q.value(5).toByteArray();
    return i;
}

void Database::saveIdentity(const LocalIdentity &i) {
    QSqlQuery q(db_);
    q.prepare("INSERT OR REPLACE INTO identity(id,user_id,username,public_key,secret_key,sign_public_key,sign_secret_key) VALUES(1,?,?,?,?,?,?)");
    q.addBindValue(i.userId); q.addBindValue(i.username); q.addBindValue(i.kxPublicKey); q.addBindValue(i.kxSecretKey);
    q.addBindValue(i.signingPublicKey); q.addBindValue(i.signingSecretKey);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::upsertPeer(const Peer &p) {
    QSqlQuery q(db_);
    q.prepare("INSERT OR REPLACE INTO peers(user_id,username,public_key,sign_public_key,fingerprint,bluetooth_address,lan_host,lan_port,relay_device_id,bluetooth_hint_address) VALUES(?,?,?,?,?,?,?,?,?,?)");
    q.addBindValue(p.userId); q.addBindValue(p.username); q.addBindValue(p.kxPublicKey); q.addBindValue(p.signingPublicKey);
    q.addBindValue(p.identityFingerprint); q.addBindValue(p.bluetoothAddress); q.addBindValue(p.lanHost); q.addBindValue(p.lanPort); q.addBindValue(p.relayDeviceId); q.addBindValue(p.bluetoothHintAddress);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QList<Peer> Database::peers() const {
    QList<Peer> out;
    QSqlQuery q("SELECT user_id,username,public_key,sign_public_key,fingerprint,bluetooth_address,lan_host,lan_port,relay_device_id,bluetooth_hint_address FROM peers", db_);
    while (q.next()) {
        Peer p;
        p.userId=q.value(0).toString(); p.username=q.value(1).toString(); p.kxPublicKey=q.value(2).toByteArray();
        p.signingPublicKey=q.value(3).toByteArray(); p.identityFingerprint=q.value(4).toString();
        p.bluetoothAddress=q.value(5).toString(); p.lanHost=q.value(6).toString(); p.lanPort=q.value(7).toUInt(); p.relayDeviceId=q.value(8).toString(); p.bluetoothHintAddress=q.value(9).toString();
        // Addresses were learned through authenticated HELLOs; a persisted address
        // is capability evidence, not live reachability.
        p.connectivity.bluetoothCapable = !p.bluetoothAddress.isEmpty() || !p.bluetoothHintAddress.isEmpty();
        out.append(p);
    }
    return out;
}

void Database::saveConversation(const Conversation &c) {
    QJsonArray a; for (const auto &id : c.memberIds) a.append(id);
    QSqlQuery q(db_); q.prepare("INSERT OR REPLACE INTO conversations(id,type,name,member_ids,updated_at_ms) VALUES(?,?,?,?,?)");
    q.addBindValue(c.id); q.addBindValue(static_cast<int>(c.type)); q.addBindValue(c.name);
    q.addBindValue(QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact)));
    q.addBindValue(c.updatedAtMs);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QList<Conversation> Database::conversations() const {
    QList<Conversation> out; QSqlQuery q("SELECT id,type,name,member_ids,updated_at_ms FROM conversations", db_);
    while (q.next()) {
        Conversation c; c.id=q.value(0).toString(); c.type=static_cast<ConversationType>(q.value(1).toInt()); c.name=q.value(2).toString();
        for (const auto &v : QJsonDocument::fromJson(q.value(3).toString().toUtf8()).array()) c.memberIds << v.toString();
        c.updatedAtMs=q.value(4).toLongLong();
        out << c;
    }
    return out;
}

void Database::saveMessage(const Message &m, const QString &state) {
    QSqlQuery q(db_);
    q.prepare("INSERT INTO messages(id,conversation_id,sender_id,text,timestamp_ms,state,reply_to_message_id,edited_at_ms,kind,file_transfer_id,file_name,file_mime_type,file_size,file_sha256) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO NOTHING");
    q.addBindValue(m.id); q.addBindValue(m.conversationId); q.addBindValue(m.senderId); q.addBindValue(nonNullText(m.text));
    q.addBindValue(m.timestampMs); q.addBindValue(state); q.addBindValue(nonNullText(m.replyToMessageId)); q.addBindValue(m.editedAtMs);
    q.addBindValue(m.kind); q.addBindValue(nonNullText(m.fileTransferId)); q.addBindValue(nonNullText(m.fileName)); q.addBindValue(nonNullText(m.fileMimeType));
    q.addBindValue(m.fileSize); q.addBindValue(m.fileSha256);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

Message Database::messageById(const QString &messageId) const {
    Message m;
    QSqlQuery q(db_);
    q.prepare("SELECT id,conversation_id,sender_id,text,timestamp_ms,reply_to_message_id,edited_at_ms,kind,file_transfer_id,file_name,file_mime_type,file_size,file_sha256 FROM messages WHERE id=?");
    q.addBindValue(messageId);
    if (!q.exec() || !q.next()) return m;
    m.id=q.value(0).toString(); m.conversationId=q.value(1).toString(); m.senderId=q.value(2).toString();
    m.text=q.value(3).toString(); m.timestampMs=q.value(4).toLongLong();
    m.replyToMessageId=q.value(5).toString(); m.editedAtMs=q.value(6).toLongLong();
    m.kind=q.value(7).toString(); m.fileTransferId=q.value(8).toString(); m.fileName=q.value(9).toString();
    m.fileMimeType=q.value(10).toString(); m.fileSize=q.value(11).toLongLong(); m.fileSha256=q.value(12).toByteArray();
    return m;
}

bool Database::updateMessageText(const QString &messageId, const QString &senderId,
                                 const QString &conversationId, const QString &text, qint64 editedAtMs) {
    if (messageId.isEmpty() || senderId.isEmpty() || conversationId.isEmpty() || text.trimmed().isEmpty()) return false;
    QSqlQuery q(db_);
    q.prepare("UPDATE messages SET text=?,edited_at_ms=? WHERE id=? AND sender_id=? AND conversation_id=? AND edited_at_ms<=?");
    q.addBindValue(text); q.addBindValue(editedAtMs); q.addBindValue(messageId); q.addBindValue(senderId);
    q.addBindValue(conversationId); q.addBindValue(editedAtMs);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    return q.numRowsAffected() > 0;
}

void Database::saveMessageEdit(const QString &messageId, const QString &senderId,
                               const QString &conversationId, const QString &text, qint64 editedAtMs) {
    if (messageId.isEmpty() || senderId.isEmpty() || conversationId.isEmpty() || text.trimmed().isEmpty() || editedAtMs <= 0) return;
    QSqlQuery q(db_);
    q.prepare("INSERT INTO message_edits(message_id,sender_id,conversation_id,text,edited_at_ms) VALUES(?,?,?,?,?) "
              "ON CONFLICT(message_id) DO UPDATE SET sender_id=excluded.sender_id,conversation_id=excluded.conversation_id,text=excluded.text,edited_at_ms=excluded.edited_at_ms "
              "WHERE excluded.edited_at_ms>=message_edits.edited_at_ms");
    q.addBindValue(messageId); q.addBindValue(senderId); q.addBindValue(conversationId); q.addBindValue(text); q.addBindValue(editedAtMs);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

bool Database::applyStoredMessageEdit(const QString &messageId, const QString &senderId,
                                      const QString &conversationId) {
    QSqlQuery q(db_);
    q.prepare("SELECT text,edited_at_ms FROM message_edits WHERE message_id=? AND sender_id=? AND conversation_id=?");
    q.addBindValue(messageId); q.addBindValue(senderId); q.addBindValue(conversationId);
    if (!q.exec() || !q.next()) return false;
    return updateMessageText(messageId, senderId, conversationId, q.value(0).toString(), q.value(1).toLongLong());
}

void Database::saveDelivery(const QString &messageId, const QString &recipientId, const QString &state, const QString &transport) {
    QSqlQuery q(db_); q.prepare("INSERT INTO deliveries(message_id,recipient_id,state,transport) VALUES(?,?,?,?) ON CONFLICT(message_id,recipient_id) DO UPDATE SET state=CASE WHEN deliveries.state='read' THEN deliveries.state ELSE excluded.state END,transport=excluded.transport");
    q.addBindValue(messageId); q.addBindValue(recipientId); q.addBindValue(state); q.addBindValue(transport);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::updateDelivery(const QString &messageId, const QString &recipientId, const QString &state, const QString &transport) {
    QSqlQuery q(db_);
    if (transport.isEmpty()) {
        q.prepare("UPDATE deliveries SET state=CASE WHEN state='read' THEN state ELSE ? END WHERE message_id=? AND recipient_id=?");
        q.addBindValue(state); q.addBindValue(messageId); q.addBindValue(recipientId);
    } else {
        q.prepare("UPDATE deliveries SET state=CASE WHEN state='read' THEN state ELSE ? END, transport=? WHERE message_id=? AND recipient_id=?");
        q.addBindValue(state); q.addBindValue(transport); q.addBindValue(messageId); q.addBindValue(recipientId);
    }
    q.exec();
}

bool Database::markDeliveryRead(const QString &messageId, const QString &recipientId) {
    QSqlQuery q(db_);
    q.prepare("UPDATE deliveries SET state='read' WHERE message_id=? AND recipient_id=?");
    q.addBindValue(messageId); q.addBindValue(recipientId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    return q.numRowsAffected() > 0;
}

QStringList Database::unviewedMessageIds(const QString &conversationId) const {
    QStringList ids;
    QSqlQuery q(db_);
    q.prepare("SELECT id FROM messages WHERE conversation_id=? AND state='received-unviewed' AND kind='text' ORDER BY timestamp_ms,id");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    while (q.next()) ids << q.value(0).toString();
    return ids;
}

void Database::markIncomingViewed(const QString &messageId) {
    QSqlQuery q(db_);
    q.prepare("UPDATE messages SET state='received' WHERE id=? AND state='received-unviewed'");
    q.addBindValue(messageId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QStringList Database::deliveryStates(const QString &messageId) const {
    QStringList states;
    QSqlQuery q(db_); q.prepare("SELECT state FROM deliveries WHERE message_id=? ORDER BY recipient_id");
    q.addBindValue(messageId); q.exec();
    while (q.next()) states << q.value(0).toString();
    return states;
}

QStringList Database::pendingPeerMessageIds(const QString &recipientId, const QString &senderId) const {
    QStringList ids;
    QSqlQuery q(db_);
    q.prepare("SELECT d.message_id FROM deliveries d JOIN messages m ON m.id=d.message_id WHERE d.recipient_id=? AND d.state='pending-peer' AND m.sender_id=? ORDER BY m.timestamp_ms");
    q.addBindValue(recipientId); q.addBindValue(senderId); q.exec();
    while (q.next()) ids << q.value(0).toString();
    return ids;
}

bool Database::hasMessage(const QString &messageId) const {
    QSqlQuery q(db_); q.prepare("SELECT 1 FROM messages WHERE id=?"); q.addBindValue(messageId); q.exec(); return q.next();
}

QList<Message> Database::messages(const QString &conversationId) const {
    QList<Message> out; QSqlQuery q(db_);
    q.prepare("SELECT id,conversation_id,sender_id,text,timestamp_ms,reply_to_message_id,edited_at_ms,kind,file_transfer_id,file_name,file_mime_type,file_size,file_sha256 FROM messages WHERE conversation_id=? ORDER BY timestamp_ms");
    q.addBindValue(conversationId); q.exec();
    while(q.next()) {
        Message m; m.id=q.value(0).toString(); m.conversationId=q.value(1).toString(); m.senderId=q.value(2).toString();
        m.text=q.value(3).toString(); m.timestampMs=q.value(4).toLongLong();
        m.replyToMessageId=q.value(5).toString(); m.editedAtMs=q.value(6).toLongLong();
        m.kind=q.value(7).toString(); m.fileTransferId=q.value(8).toString(); m.fileName=q.value(9).toString();
        m.fileMimeType=q.value(10).toString(); m.fileSize=q.value(11).toLongLong(); m.fileSha256=q.value(12).toByteArray(); out << m;
    }
    return out;
}

Message Database::latestMessage(const QString &conversationId) const {
    Message m;
    QSqlQuery q(db_);
    q.prepare("SELECT id,conversation_id,sender_id,text,timestamp_ms,reply_to_message_id,edited_at_ms,kind,file_transfer_id,file_name,file_mime_type,file_size,file_sha256 FROM messages WHERE conversation_id=? ORDER BY timestamp_ms DESC LIMIT 1");
    q.addBindValue(conversationId);
    if (!q.exec() || !q.next()) return m;
    m.id=q.value(0).toString(); m.conversationId=q.value(1).toString(); m.senderId=q.value(2).toString();
    m.text=q.value(3).toString(); m.timestampMs=q.value(4).toLongLong();
    m.replyToMessageId=q.value(5).toString(); m.editedAtMs=q.value(6).toLongLong();
    m.kind=q.value(7).toString(); m.fileTransferId=q.value(8).toString(); m.fileName=q.value(9).toString();
    m.fileMimeType=q.value(10).toString(); m.fileSize=q.value(11).toLongLong(); m.fileSha256=q.value(12).toByteArray();
    return m;
}

qint64 Database::lastMessageTimestamp(const QString &conversationId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT COALESCE(MAX(timestamp_ms),0) FROM messages WHERE conversation_id=?");
    q.addBindValue(conversationId);
    return q.exec() && q.next() ? q.value(0).toLongLong() : 0;
}

void Database::saveFileTransfer(const FileTransfer &t) {
    QSqlQuery q(db_);
    q.prepare("INSERT INTO file_transfers(transfer_id,message_id,conversation_id,sender_id,direction,file_name,mime_type,file_size,sha256,chunk_size,total_chunks,local_path,state,created_at_ms,updated_at_ms) "
              "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) "
              "ON CONFLICT(transfer_id) DO UPDATE SET message_id=excluded.message_id,conversation_id=excluded.conversation_id,sender_id=excluded.sender_id,direction=excluded.direction,file_name=excluded.file_name,mime_type=excluded.mime_type,file_size=excluded.file_size,sha256=excluded.sha256,chunk_size=excluded.chunk_size,total_chunks=excluded.total_chunks,local_path=excluded.local_path,state=excluded.state,updated_at_ms=excluded.updated_at_ms");
    q.addBindValue(t.id); q.addBindValue(t.messageId); q.addBindValue(t.conversationId); q.addBindValue(t.senderId);
    q.addBindValue(static_cast<int>(t.direction)); q.addBindValue(t.fileName); q.addBindValue(nonNullText(t.mimeType)); q.addBindValue(t.fileSize);
    q.addBindValue(t.sha256); q.addBindValue(t.chunkSize); q.addBindValue(t.totalChunks); q.addBindValue(nonNullText(t.localPath));
    q.addBindValue(t.state); q.addBindValue(t.createdAtMs); q.addBindValue(t.updatedAtMs);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

FileTransfer Database::fileTransfer(const QString &transferId) const {
    FileTransfer t;
    QSqlQuery q(db_);
    q.prepare("SELECT transfer_id,message_id,conversation_id,sender_id,direction,file_name,mime_type,file_size,sha256,chunk_size,total_chunks,local_path,state,created_at_ms,updated_at_ms FROM file_transfers WHERE transfer_id=?");
    q.addBindValue(transferId);
    if (!q.exec() || !q.next()) return t;
    t.id=q.value(0).toString(); t.messageId=q.value(1).toString(); t.conversationId=q.value(2).toString(); t.senderId=q.value(3).toString();
    t.direction=static_cast<FileTransferDirection>(q.value(4).toInt()); t.fileName=q.value(5).toString(); t.mimeType=q.value(6).toString();
    t.fileSize=q.value(7).toLongLong(); t.sha256=q.value(8).toByteArray(); t.chunkSize=q.value(9).toInt(); t.totalChunks=q.value(10).toInt();
    t.localPath=q.value(11).toString(); t.state=q.value(12).toString(); t.createdAtMs=q.value(13).toLongLong(); t.updatedAtMs=q.value(14).toLongLong();
    return t;
}

FileTransfer Database::fileTransferForMessage(const QString &messageId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT transfer_id FROM file_transfers WHERE message_id=? LIMIT 1");
    q.addBindValue(messageId);
    if (!q.exec() || !q.next()) return {};
    return fileTransfer(q.value(0).toString());
}

QList<FileTransfer> Database::fileTransfers(const QString &conversationId, int limit) const {
    QList<FileTransfer> out;
    if (conversationId.isEmpty() || limit <= 0) return out;
    QSqlQuery q(db_);
    q.prepare("SELECT transfer_id,message_id,conversation_id,sender_id,direction,file_name,mime_type,file_size,sha256,chunk_size,total_chunks,local_path,state,created_at_ms,updated_at_ms "
              "FROM file_transfers WHERE conversation_id=? ORDER BY updated_at_ms DESC, created_at_ms DESC LIMIT ?");
    q.addBindValue(conversationId);
    q.addBindValue(limit);
    if (!q.exec()) return out;
    while (q.next()) {
        FileTransfer t;
        t.id=q.value(0).toString(); t.messageId=q.value(1).toString(); t.conversationId=q.value(2).toString(); t.senderId=q.value(3).toString();
        t.direction=static_cast<FileTransferDirection>(q.value(4).toInt()); t.fileName=q.value(5).toString(); t.mimeType=q.value(6).toString();
        t.fileSize=q.value(7).toLongLong(); t.sha256=q.value(8).toByteArray(); t.chunkSize=q.value(9).toInt(); t.totalChunks=q.value(10).toInt();
        t.localPath=q.value(11).toString(); t.state=q.value(12).toString(); t.createdAtMs=q.value(13).toLongLong(); t.updatedAtMs=q.value(14).toLongLong();
        out << t;
    }
    return out;
}

void Database::updateFileTransferState(const QString &transferId, const QString &state, const QString &localPath) {
    QSqlQuery q(db_);
    if (localPath.isEmpty()) {
        q.prepare("UPDATE file_transfers SET state=?,updated_at_ms=? WHERE transfer_id=?");
        q.addBindValue(state); q.addBindValue(QDateTime::currentMSecsSinceEpoch()); q.addBindValue(transferId);
    } else {
        q.prepare("UPDATE file_transfers SET state=?,local_path=?,updated_at_ms=? WHERE transfer_id=?");
        q.addBindValue(state); q.addBindValue(localPath); q.addBindValue(QDateTime::currentMSecsSinceEpoch()); q.addBindValue(transferId);
    }
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::saveFileChunk(const QString &transferId, int chunkIndex, const QString &messageId, bool received) {
    QSqlQuery q(db_);
    q.prepare("INSERT INTO file_chunks(transfer_id,chunk_index,message_id,received) VALUES(?,?,?,?) "
              "ON CONFLICT(transfer_id,chunk_index) DO UPDATE SET message_id=excluded.message_id,received=MAX(file_chunks.received,excluded.received)");
    q.addBindValue(transferId); q.addBindValue(chunkIndex); q.addBindValue(messageId); q.addBindValue(received ? 1 : 0);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::markFileChunkReceived(const QString &transferId, int chunkIndex, const QString &messageId) {
    saveFileChunk(transferId, chunkIndex, messageId, true);
}

bool Database::fileChunkReceived(const QString &transferId, int chunkIndex) const {
    QSqlQuery q(db_);
    q.prepare("SELECT received FROM file_chunks WHERE transfer_id=? AND chunk_index=?");
    q.addBindValue(transferId); q.addBindValue(chunkIndex);
    return q.exec() && q.next() && q.value(0).toInt() != 0;
}

int Database::receivedFileChunkCount(const QString &transferId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT COUNT(*) FROM file_chunks WHERE transfer_id=? AND received<>0");
    q.addBindValue(transferId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

QString Database::fileTransferForChunkMessage(const QString &messageId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT transfer_id FROM file_chunks WHERE message_id=? LIMIT 1");
    q.addBindValue(messageId);
    return q.exec() && q.next() ? q.value(0).toString() : QString{};
}

QString Database::fileChunkMessageId(const QString &transferId, int chunkIndex) const {
    QSqlQuery q(db_);
    q.prepare("SELECT message_id FROM file_chunks WHERE transfer_id=? AND chunk_index=? LIMIT 1");
    q.addBindValue(transferId); q.addBindValue(chunkIndex);
    return q.exec() && q.next() ? q.value(0).toString() : QString{};
}

int Database::deliveredFileChunkCount(const QString &transferId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT COUNT(*) FROM file_chunks fc WHERE fc.transfer_id=? AND EXISTS(SELECT 1 FROM deliveries d WHERE d.message_id=fc.message_id) AND NOT EXISTS(SELECT 1 FROM deliveries d WHERE d.message_id=fc.message_id AND d.state<>'delivered')");
    q.addBindValue(transferId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::totalFileChunkDeliveryCount(const QString &transferId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT COUNT(*) FROM deliveries d JOIN file_chunks fc ON fc.message_id=d.message_id WHERE fc.transfer_id=?");
    q.addBindValue(transferId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

int Database::deliveredFileChunkDeliveryCount(const QString &transferId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT COUNT(*) FROM deliveries d JOIN file_chunks fc ON fc.message_id=d.message_id WHERE fc.transfer_id=? AND d.state='delivered'");
    q.addBindValue(transferId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

void Database::cancelFileTransferQueues(const QString &transferId) {
    QSqlQuery q(db_);
    q.prepare("DELETE FROM outbox WHERE logical_id IN (SELECT message_id FROM file_chunks WHERE transfer_id=?)");
    q.addBindValue(transferId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE file_transfers SET state='cancelled',updated_at_ms=? WHERE transfer_id=?");
    q.addBindValue(QDateTime::currentMSecsSinceEpoch()); q.addBindValue(transferId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

bool Database::conversationPinned(const QString &conversationId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT pinned FROM conversation_state WHERE conversation_id=?");
    q.addBindValue(conversationId);
    return q.exec() && q.next() && q.value(0).toInt() != 0;
}

void Database::setConversationPinned(const QString &conversationId, bool pinned) {
    if (conversationId.isEmpty()) return;
    QSqlQuery q(db_);
    q.prepare("INSERT OR IGNORE INTO conversation_state(conversation_id) VALUES(?)");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE conversation_state SET pinned=? WHERE conversation_id=?");
    q.addBindValue(pinned ? 1 : 0); q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

int Database::conversationUnreadCount(const QString &conversationId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT unread_count FROM conversation_state WHERE conversation_id=?");
    q.addBindValue(conversationId);
    return q.exec() && q.next() ? qMax(0, q.value(0).toInt()) : 0;
}

void Database::incrementConversationUnread(const QString &conversationId) {
    if (conversationId.isEmpty()) return;
    QSqlQuery q(db_);
    q.prepare("INSERT OR IGNORE INTO conversation_state(conversation_id) VALUES(?)");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE conversation_state SET unread_count=unread_count+1 WHERE conversation_id=?");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::markConversationRead(const QString &conversationId, qint64 readAtMs) {
    if (conversationId.isEmpty()) return;
    QSqlQuery q(db_);
    q.prepare("INSERT OR IGNORE INTO conversation_state(conversation_id) VALUES(?)");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE conversation_state SET unread_count=0,last_read_ms=? WHERE conversation_id=?");
    q.addBindValue(readAtMs); q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::markConversationUnread(const QString &conversationId) {
    if (conversationId.isEmpty()) return;
    QSqlQuery q(db_);
    q.prepare("INSERT OR IGNORE INTO conversation_state(conversation_id) VALUES(?)");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE conversation_state SET unread_count=CASE WHEN unread_count<1 THEN 1 ELSE unread_count END WHERE conversation_id=?");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QString Database::conversationDraft(const QString &conversationId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT draft FROM conversation_state WHERE conversation_id=?");
    q.addBindValue(conversationId);
    return q.exec() && q.next() ? q.value(0).toString() : QString{};
}

void Database::setConversationDraft(const QString &conversationId, const QString &draft) {
    if (conversationId.isEmpty()) return;
    QSqlQuery q(db_);
    q.prepare("INSERT OR IGNORE INTO conversation_state(conversation_id) VALUES(?)");
    q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
    q.prepare("UPDATE conversation_state SET draft=? WHERE conversation_id=?");
    q.addBindValue(nonNullText(draft.left(8192))); q.addBindValue(conversationId);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::deleteMessage(const QString &messageId) {
    if (messageId.isEmpty()) return;
    if (!db_.transaction()) throw std::runtime_error(db_.lastError().text().toStdString());
    QSqlQuery q(db_);
    q.prepare("DELETE FROM outbox WHERE logical_id=?");
    q.addBindValue(messageId);
    if (!q.exec()) { db_.rollback(); throw std::runtime_error(q.lastError().text().toStdString()); }
    q.prepare("DELETE FROM deliveries WHERE message_id=?");
    q.addBindValue(messageId);
    if (!q.exec()) { db_.rollback(); throw std::runtime_error(q.lastError().text().toStdString()); }
    q.prepare("DELETE FROM message_edits WHERE message_id=?");
    q.addBindValue(messageId);
    if (!q.exec()) { db_.rollback(); throw std::runtime_error(q.lastError().text().toStdString()); }
    q.prepare("DELETE FROM messages WHERE id=?");
    q.addBindValue(messageId);
    if (!q.exec()) { db_.rollback(); throw std::runtime_error(q.lastError().text().toStdString()); }
    if (!db_.commit()) throw std::runtime_error(db_.lastError().text().toStdString());
}

void Database::saveMessageTombstone(const QString &messageId, const QString &senderId,
                                    const QString &conversationId, qint64 deletedAtMs) {
    QSqlQuery q(db_);
    q.prepare("INSERT OR REPLACE INTO message_tombstones(message_id,sender_id,conversation_id,deleted_at_ms) VALUES(?,?,?,?)");
    q.addBindValue(messageId); q.addBindValue(senderId); q.addBindValue(conversationId); q.addBindValue(deletedAtMs);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QString Database::messageTombstoneSender(const QString &messageId) const {
    QSqlQuery q(db_);
    q.prepare("SELECT sender_id FROM message_tombstones WHERE message_id=?");
    q.addBindValue(messageId);
    if (!q.exec() || !q.next()) return {};
    return q.value(0).toString();
}

void Database::saveOutbox(const OutboxEntry &e) {
    QSqlQuery q(db_);
    q.prepare("INSERT OR REPLACE INTO outbox(id,target_id,payload,policy,kind,logical_id,created_at_ms,next_attempt_ms,expires_at_ms,attempts) VALUES(?,?,?,?,?,?,?,?,?,?)");
    q.addBindValue(e.id); q.addBindValue(e.targetId); q.addBindValue(e.payload); q.addBindValue(static_cast<int>(e.policy));
    q.addBindValue(e.kind); q.addBindValue(e.logicalId); q.addBindValue(e.createdAtMs); q.addBindValue(e.nextAttemptMs);
    q.addBindValue(e.expiresAtMs); q.addBindValue(e.attempts);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QList<OutboxEntry> Database::dueOutbox(qint64 nowMs, int limit) const {
    QList<OutboxEntry> out;
    QSqlQuery q(db_);
    q.prepare("SELECT id,target_id,payload,policy,kind,logical_id,created_at_ms,next_attempt_ms,expires_at_ms,attempts FROM outbox WHERE next_attempt_ms<=? ORDER BY next_attempt_ms LIMIT ?");
    q.addBindValue(nowMs); q.addBindValue(limit); q.exec();
    while (q.next()) {
        OutboxEntry e;
        e.id=q.value(0).toString(); e.targetId=q.value(1).toString(); e.payload=q.value(2).toByteArray();
        e.policy=static_cast<TransportPolicy>(q.value(3).toInt()); e.kind=q.value(4).toString(); e.logicalId=q.value(5).toString();
        e.createdAtMs=q.value(6).toLongLong(); e.nextAttemptMs=q.value(7).toLongLong(); e.expiresAtMs=q.value(8).toLongLong(); e.attempts=q.value(9).toInt();
        out << e;
    }
    return out;
}

QList<OutboxEntry> Database::outboxEntries() const {
    QList<OutboxEntry> out;
    QSqlQuery q("SELECT id,target_id,payload,policy,kind,logical_id,created_at_ms,next_attempt_ms,expires_at_ms,attempts FROM outbox ORDER BY created_at_ms,id", db_);
    while (q.next()) {
        OutboxEntry e;
        e.id=q.value(0).toString(); e.targetId=q.value(1).toString(); e.payload=q.value(2).toByteArray();
        e.policy=static_cast<TransportPolicy>(q.value(3).toInt()); e.kind=q.value(4).toString(); e.logicalId=q.value(5).toString();
        e.createdAtMs=q.value(6).toLongLong(); e.nextAttemptMs=q.value(7).toLongLong(); e.expiresAtMs=q.value(8).toLongLong(); e.attempts=q.value(9).toInt();
        out << e;
    }
    return out;
}

void Database::wakeOutboxForRoute(const QString &targetId, TransportType route, qint64 nowMs) {
    const auto only = route == TransportType::Bluetooth ? TransportPolicy::BluetoothOnly :
                      route == TransportType::Lan ? TransportPolicy::LanOnly : TransportPolicy::InternetOnly;
    QSqlQuery q(db_);
    q.prepare("UPDATE outbox SET next_attempt_ms=? WHERE target_id=? AND next_attempt_ms>? AND expires_at_ms>? AND policy IN (?,?,?,?,?)");
    q.addBindValue(nowMs); q.addBindValue(targetId); q.addBindValue(nowMs); q.addBindValue(nowMs);
    for (auto policy : {only, TransportPolicy::Auto, TransportPolicy::PreferBluetooth,
                        TransportPolicy::PreferLan, TransportPolicy::PreferInternet})
        q.addBindValue(static_cast<int>(policy));
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::updateOutboxRetry(const QString &id, qint64 nextAttemptMs, int attempts) {
    QSqlQuery q(db_); q.prepare("UPDATE outbox SET next_attempt_ms=?, attempts=? WHERE id=?");
    q.addBindValue(nextAttemptMs); q.addBindValue(attempts); q.addBindValue(id); q.exec();
}

void Database::updateOutboxPolicy(const QString &id, TransportPolicy policy, qint64 nextAttemptMs, int attempts) {
    QSqlQuery q(db_);
    q.prepare("UPDATE outbox SET policy=?, next_attempt_ms=?, attempts=? WHERE id=?");
    q.addBindValue(static_cast<int>(policy)); q.addBindValue(nextAttemptMs); q.addBindValue(attempts); q.addBindValue(id);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::deleteOutbox(const QString &id) {
    QSqlQuery q(db_); q.prepare("DELETE FROM outbox WHERE id=?"); q.addBindValue(id); q.exec();
}

void Database::cancelReadReceipts() {
    QSqlQuery q(db_);
    q.prepare("DELETE FROM outbox WHERE kind='read-receipt'");
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

void Database::deleteOutboxFor(const QString &logicalId, const QString &targetId, const QString &kind) {
    QSqlQuery q(db_); q.prepare("DELETE FROM outbox WHERE logical_id=? AND target_id=? AND kind=?");
    q.addBindValue(logicalId); q.addBindValue(targetId); q.addBindValue(kind); q.exec();
}

int Database::outboxCount() const {
    QSqlQuery q("SELECT COUNT(*) FROM outbox", db_); return q.next() ? q.value(0).toInt() : 0;
}

void Database::saveRelaySpool(const RelaySpoolEntry &e) {
    QSqlQuery q(db_);
    q.prepare("INSERT OR REPLACE INTO relay_spool(packet_id,target_id,payload,policy,created_at_ms,next_attempt_ms,expires_at_ms,attempts) VALUES(?,?,?,?,?,?,?,?)");
    q.addBindValue(e.packetId); q.addBindValue(e.targetId); q.addBindValue(e.payload); q.addBindValue(static_cast<int>(e.policy));
    q.addBindValue(e.createdAtMs); q.addBindValue(e.nextAttemptMs); q.addBindValue(e.expiresAtMs); q.addBindValue(e.attempts);
    if (!q.exec()) throw std::runtime_error(q.lastError().text().toStdString());
}

QList<RelaySpoolEntry> Database::dueRelaySpool(qint64 nowMs, int limit) const {
    QList<RelaySpoolEntry> out;
    QSqlQuery q(db_);
    q.prepare("SELECT packet_id,target_id,payload,policy,created_at_ms,next_attempt_ms,expires_at_ms,attempts FROM relay_spool WHERE next_attempt_ms<=? ORDER BY next_attempt_ms LIMIT ?");
    q.addBindValue(nowMs); q.addBindValue(limit); q.exec();
    while (q.next()) {
        RelaySpoolEntry e;
        e.packetId=q.value(0).toString(); e.targetId=q.value(1).toString(); e.payload=q.value(2).toByteArray();
        e.policy=static_cast<TransportPolicy>(q.value(3).toInt()); e.createdAtMs=q.value(4).toLongLong();
        e.nextAttemptMs=q.value(5).toLongLong(); e.expiresAtMs=q.value(6).toLongLong(); e.attempts=q.value(7).toInt();
        out << e;
    }
    return out;
}

void Database::updateRelaySpoolRetry(const QString &packetId, qint64 nextAttemptMs, int attempts) {
    QSqlQuery q(db_); q.prepare("UPDATE relay_spool SET next_attempt_ms=?, attempts=? WHERE packet_id=?");
    q.addBindValue(nextAttemptMs); q.addBindValue(attempts); q.addBindValue(packetId); q.exec();
}

void Database::deleteRelaySpool(const QString &packetId) {
    QSqlQuery q(db_); q.prepare("DELETE FROM relay_spool WHERE packet_id=?"); q.addBindValue(packetId); q.exec();
}

int Database::relaySpoolCount() const {
    QSqlQuery q("SELECT COUNT(*) FROM relay_spool", db_); return q.next() ? q.value(0).toInt() : 0;
}

void Database::trimRelaySpool(int maxEntries) {
    if (maxEntries < 1) return;
    QSqlQuery q(db_);
    q.prepare("DELETE FROM relay_spool WHERE packet_id IN (SELECT packet_id FROM relay_spool ORDER BY created_at_ms DESC LIMIT -1 OFFSET ?)");
    q.addBindValue(maxEntries); q.exec();
}

void Database::deleteExpiredReliability(qint64 nowMs) {
    QSqlQuery q(db_);
    q.prepare("DELETE FROM outbox WHERE expires_at_ms<=?"); q.addBindValue(nowMs); q.exec();
    q.prepare("DELETE FROM relay_spool WHERE expires_at_ms<=?"); q.addBindValue(nowMs); q.exec();
}

} // namespace ec
