#include "storage/Database.h"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <iostream>
#include <stdexcept>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;

    ec::Database db(dir.path() + "/reliability.sqlite3");
    db.migrate();

    ec::OutboxEntry out;
    out.id = "message|m1|bob";
    out.targetId = "bob";
    out.payload = R"({"type":"message"})";
    out.policy = ec::TransportPolicy::Auto;
    out.kind = "message";
    out.logicalId = "m1";
    out.createdAtMs = 100;
    out.nextAttemptMs = 100;
    out.expiresAtMs = 10000;
    db.saveOutbox(out);
    if (db.outboxCount() != 1 || db.dueOutbox(100).size() != 1) {
        std::cerr << "outbox insert/due failed\n";
        return 2;
    }
    db.updateOutboxRetry(out.id, 500, 1);
    if (!db.dueOutbox(499).isEmpty() || db.dueOutbox(500).size() != 1) {
        std::cerr << "outbox retry schedule failed\n";
        return 3;
    }
    db.updateOutboxPolicy(out.id, ec::TransportPolicy::LanOnly, 120, 0);
    const auto rebound = db.dueOutbox(120);
    if (rebound.size() != 1 || rebound.first().policy != ec::TransportPolicy::LanOnly || rebound.first().attempts != 0) {
        std::cerr << "outbox policy rebind failed\n";
        return 11;
    }
    if (db.outboxEntries().size() != 1) {
        std::cerr << "outbox enumeration failed\n";
        return 12;
    }
    db.deleteOutboxFor("m1", "bob", "message");
    if (db.outboxCount() != 0) {
        std::cerr << "outbox delete failed\n";
        return 4;
    }

    ec::Message message;
    message.id = "m-delete";
    message.conversationId = "c1";
    message.senderId = "alice";
    message.text = "delete me";
    message.timestampMs = 123;
    db.saveMessage(message, "local");
    if (!db.hasMessage(message.id) || db.messageById(message.id).text != message.text) {
        std::cerr << "plain message persistence failed\n";
        return 28;
    }
    auto duplicate = message;
    duplicate.text = "must not overwrite";
    db.saveMessage(duplicate, "local");
    if (db.messageById(message.id).text != message.text) {
        std::cerr << "duplicate message overwrote original\n";
        return 29;
    }
    auto invalid = message;
    invalid.id = "invalid-missing-sender";
    invalid.senderId = QString{};
    bool rejected = false;
    try { db.saveMessage(invalid, "local"); }
    catch (const std::runtime_error &) { rejected = true; }
    if (!rejected || db.hasMessage(invalid.id)) {
        std::cerr << "invalid message silently accepted\n";
        return 30;
    }
    db.saveDelivery(message.id, "bob", "pending-retry");
    out.id = "message|m-delete|bob";
    out.logicalId = message.id;
    out.targetId = "bob";
    db.saveOutbox(out);
    db.saveMessageTombstone(message.id, message.senderId, message.conversationId, 456);
    if (db.messageTombstoneSender(message.id) != "alice") {
        std::cerr << "tombstone insert failed\n";
        return 5;
    }
    db.deleteMessage(message.id);
    if (db.hasMessage(message.id) || db.outboxCount() != 0) {
        std::cerr << "message delete cleanup failed\n";
        return 6;
    }

    ec::Conversation group;
    group.id = "group-1";
    group.type = ec::ConversationType::Group;
    group.name = "Group";
    group.memberIds = {"alice", "bob"};
    group.updatedAtMs = 999;
    db.saveConversation(group);
    const auto groups = db.conversations();
    bool foundGroup = false;
    for (const auto &c : groups) {
        if (c.id == group.id && c.updatedAtMs == group.updatedAtMs && c.memberIds.contains("bob")) {
            foundGroup = true;
            break;
        }
    }
    if (!foundGroup) {
        std::cerr << "group metadata persistence failed\n";
        return 7;
    }

    db.setConversationPinned(group.id, true);
    if (!db.conversationPinned(group.id)) {
        std::cerr << "conversation pin persistence failed\n";
        return 13;
    }
    db.incrementConversationUnread(group.id);
    db.incrementConversationUnread(group.id);
    if (db.conversationUnreadCount(group.id) != 2) {
        std::cerr << "unread counter failed\n";
        return 14;
    }
    db.markConversationRead(group.id, 1234);
    if (db.conversationUnreadCount(group.id) != 0) {
        std::cerr << "mark read failed\n";
        return 15;
    }
    db.markConversationUnread(group.id);
    if (db.conversationUnreadCount(group.id) != 1) {
        std::cerr << "mark unread failed\n";
        return 16;
    }
    db.setConversationDraft(group.id, "draft survives UI switches");
    if (db.conversationDraft(group.id) != "draft survives UI switches") {
        std::cerr << "draft persistence failed\n";
        return 17;
    }

    db.setConversationDraft(group.id, QString{});
    if (!db.conversationDraft(group.id).isEmpty()) {
        std::cerr << "null draft clear failed\n";
        return 31;
    }

    ec::Message reply;
    reply.id = "reply-1";
    reply.conversationId = group.id;
    reply.senderId = "alice";
    reply.text = "reply body";
    reply.replyToMessageId = "quoted-1";
    reply.timestampMs = 1500;
    db.saveMessage(reply, "local");
    const auto storedReply = db.messageById(reply.id);
    if (storedReply.id != reply.id || storedReply.text != reply.text ||
        storedReply.replyToMessageId != "quoted-1" || storedReply.editedAtMs != 0) {
        std::cerr << "reply metadata persistence failed\n";
        return 18;
    }

    db.saveMessageEdit(reply.id, "alice", group.id, "edited reply", 1600);
    if (!db.applyStoredMessageEdit(reply.id, "alice", group.id)) {
        std::cerr << "message edit apply failed\n";
        return 19;
    }
    const auto editedReply = db.messageById(reply.id);
    if (editedReply.text != "edited reply" || editedReply.editedAtMs != 1600 ||
        editedReply.replyToMessageId != "quoted-1") {
        std::cerr << "message edit persistence failed\n";
        return 20;
    }

    db.saveMessageEdit("late-message", "bob", group.id, "late edited text", 1800);
    ec::Message late;
    late.id = "late-message";
    late.conversationId = group.id;
    late.senderId = "bob";
    late.text = "old text";
    late.timestampMs = 1700;
    db.saveMessage(late, "received");
    if (!db.applyStoredMessageEdit(late.id, late.senderId, late.conversationId) ||
        db.messageById(late.id).text != "late edited text") {
        std::cerr << "out-of-order edit persistence failed\n";
        return 21;
    }

    ec::Message fileMessage;
    fileMessage.id = "file-message-1";
    fileMessage.conversationId = group.id;
    fileMessage.senderId = "alice";
    fileMessage.kind = "file";
    fileMessage.fileTransferId = "transfer-1";
    fileMessage.fileName = "demo.bin";
    fileMessage.fileMimeType = "application/octet-stream";
    fileMessage.fileSize = 512;
    fileMessage.fileSha256 = QByteArray(32, '\x11');
    fileMessage.timestampMs = 2000;
    db.saveMessage(fileMessage, "local");
    const auto storedFileMessage = db.messageById(fileMessage.id);
    if (storedFileMessage.id != fileMessage.id || !storedFileMessage.text.isEmpty() ||
        storedFileMessage.kind != "file" || storedFileMessage.fileTransferId != "transfer-1" ||
        storedFileMessage.fileName != "demo.bin" || storedFileMessage.fileSize != 512 ||
        storedFileMessage.fileSha256 != fileMessage.fileSha256) {
        std::cerr << "file message metadata persistence failed\n";
        return 22;
    }

    ec::FileTransfer transfer;
    transfer.id = "transfer-1";
    transfer.messageId = fileMessage.id;
    transfer.conversationId = group.id;
    transfer.senderId = "alice";
    transfer.direction = ec::FileTransferDirection::Outgoing;
    transfer.fileName = "demo.bin";
    transfer.mimeType = "application/octet-stream";
    transfer.fileSize = 512;
    transfer.sha256 = fileMessage.fileSha256;
    transfer.chunkSize = 256;
    transfer.totalChunks = 2;
    transfer.localPath = "/tmp/demo.bin";
    transfer.state = "sending";
    transfer.createdAtMs = 2000;
    transfer.updatedAtMs = 2000;
    db.saveFileTransfer(transfer);
    if (db.fileTransfer("transfer-1").fileName != "demo.bin" ||
        db.fileTransferForMessage(fileMessage.id).id != "transfer-1") {
        std::cerr << "file transfer persistence failed\n";
        return 23;
    }
    auto noOptional = transfer;
    noOptional.mimeType = QString{};
    noOptional.localPath = QString{};
    db.saveFileTransfer(noOptional);
    const auto storedOptional = db.fileTransfer(transfer.id);
    if (storedOptional.id != transfer.id || !storedOptional.mimeType.isEmpty() || !storedOptional.localPath.isEmpty()) {
        std::cerr << "optional file transfer fields failed\n";
        return 32;
    }
    db.saveFileTransfer(transfer);
    const auto transferList = db.fileTransfers(group.id, 10);
    if (transferList.size() != 1 || transferList.first().id != "transfer-1") {
        std::cerr << "file transfer list query failed\n";
        return 27;
    }

    db.saveFileChunk("transfer-1", 0, "chunk-0", false);
    db.saveFileChunk("transfer-1", 1, "chunk-1", false);
    db.saveDelivery("chunk-0", "bob", "delivered");
    db.saveDelivery("chunk-1", "bob", "pending-retry");
    if (db.fileTransferForChunkMessage("chunk-0") != "transfer-1" ||
        db.fileChunkMessageId("transfer-1", 0) != "chunk-0" ||
        db.totalFileChunkDeliveryCount("transfer-1") != 2 ||
        db.deliveredFileChunkDeliveryCount("transfer-1") != 1 ||
        db.deliveredFileChunkCount("transfer-1") != 1) {
        std::cerr << "file chunk delivery accounting failed\n";
        return 24;
    }
    db.markFileChunkReceived("transfer-1", 0, "chunk-0");
    if (!db.fileChunkReceived("transfer-1", 0) || db.receivedFileChunkCount("transfer-1") != 1) {
        std::cerr << "file receive resume state failed\n";
        return 25;
    }

    ec::OutboxEntry chunkOut;
    chunkOut.id = "message|chunk-1|bob";
    chunkOut.targetId = "bob";
    chunkOut.payload = R"({"type":"message"})";
    chunkOut.policy = ec::TransportPolicy::PreferLan;
    chunkOut.kind = "message";
    chunkOut.logicalId = "chunk-1";
    chunkOut.createdAtMs = 2000;
    chunkOut.nextAttemptMs = 2000;
    chunkOut.expiresAtMs = 9000;
    db.saveOutbox(chunkOut);
    db.cancelFileTransferQueues("transfer-1");
    if (db.outboxCount() != 0 || db.fileTransfer("transfer-1").state != "cancelled") {
        std::cerr << "file transfer cancellation failed\n";
        return 26;
    }

    ec::RelaySpoolEntry relay;
    relay.packetId = "p1";
    relay.targetId = "carol";
    relay.payload = R"({"type":"relay"})";
    relay.createdAtMs = 100;
    relay.nextAttemptMs = 100;
    relay.expiresAtMs = 10000;
    db.saveRelaySpool(relay);
    if (db.relaySpoolCount() != 1 || db.dueRelaySpool(100).size() != 1) {
        std::cerr << "relay spool insert/due failed\n";
        return 8;
    }
    db.updateRelaySpoolRetry("p1", 700, 2);
    if (!db.dueRelaySpool(699).isEmpty() || db.dueRelaySpool(700).size() != 1) {
        std::cerr << "relay spool retry schedule failed\n";
        return 9;
    }
    db.deleteExpiredReliability(10001);
    if (db.relaySpoolCount() != 0) {
        std::cerr << "reliability expiry failed\n";
        return 10;
    }

    std::cout << "EChat reliability + files + replies/edits + local conversation state self-test: OK\n";
    return 0;
}
