#include "crypto/CryptoEngine.h"
#include "core/Protocol.h"
#include <QCoreApplication>
#include <iostream>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    ec::CryptoEngine crypto;
    const auto alice = crypto.createIdentity("alice");
    const auto bob = crypto.createIdentity("bob");

    ec::Peer bobPeer;
    bobPeer.userId = bob.userId;
    bobPeer.username = bob.username;
    bobPeer.kxPublicKey = bob.kxPublicKey;
    bobPeer.signingPublicKey = bob.signingPublicKey;

    ec::Peer alicePeer;
    alicePeer.userId = alice.userId;
    alicePeer.username = alice.username;
    alicePeer.kxPublicKey = alice.kxPublicKey;
    alicePeer.signingPublicKey = alice.signingPublicKey;

    ec::Message m;
    m.id = "message-test";
    m.conversationId = "conversation-test";
    m.senderId = alice.userId;
    m.text = "EChat crypto self-test";
    m.kind = "text";
    m.replyToMessageId = "quoted-message";
    m.timestampMs = 1;
    m.conversationMembers = {alice.userId, bob.userId};

    auto envelope = crypto.encryptFor(m, alice, bobPeer);
    ec::Message opened;
    if (!crypto.decryptFrom(envelope, bob, alicePeer, opened) || opened.text != m.text || opened.kind != "text" ||
        opened.replyToMessageId != m.replyToMessageId) {
        std::cerr << "decrypt test failed\n";
        return 1;
    }

    envelope.cipherText[0] ^= 1;
    ec::Message tampered;
    if (crypto.decryptFrom(envelope, bob, alicePeer, tampered)) {
        std::cerr << "tamper test failed\n";
        return 2;
    }

    ec::Message control = m;
    control.id = "delete-control-test";
    control.text.clear();
    control.kind = "delete";
    control.targetMessageId = "message-test";
    const auto controlEnvelope = crypto.encryptFor(control, alice, bobPeer);
    ec::Message openedControl;
    if (!crypto.decryptFrom(controlEnvelope, bob, alicePeer, openedControl) ||
        openedControl.kind != "delete" || openedControl.targetMessageId != "message-test") {
        std::cerr << "control payload roundtrip failed\n";
        return 3;
    }

    ec::Message editControl = m;
    editControl.id = "edit-control-test";
    editControl.kind = "edit";
    editControl.targetMessageId = "message-test";
    editControl.replyToMessageId.clear();
    editControl.text = "edited text";
    editControl.timestampMs = 5;
    editControl.editedAtMs = 5;
    const auto editEnvelope = crypto.encryptFor(editControl, alice, bobPeer);
    ec::Message openedEdit;
    if (!crypto.decryptFrom(editEnvelope, bob, alicePeer, openedEdit) ||
        openedEdit.kind != "edit" || openedEdit.targetMessageId != "message-test" ||
        openedEdit.text != "edited text" || openedEdit.editedAtMs != 5) {
        std::cerr << "edit payload roundtrip failed\n";
        return 7;
    }

    ec::Message fileChunk = m;
    fileChunk.id = "file-chunk-test";
    fileChunk.kind = "file-chunk";
    fileChunk.targetMessageId = "file-message-test";
    fileChunk.replyToMessageId.clear();
    fileChunk.text.clear();
    fileChunk.fileTransferId = "transfer-test";
    fileChunk.fileName = "demo.bin";
    fileChunk.fileMimeType = "application/octet-stream";
    fileChunk.fileSize = 4;
    fileChunk.fileSha256 = QByteArray(32, '\x42');
    fileChunk.fileChunkIndex = 0;
    fileChunk.fileChunkCount = 1;
    fileChunk.fileChunkData = QByteArray("\x00\x01\x02\x03", 4);
    const auto fileEnvelope = crypto.encryptFor(fileChunk, alice, bobPeer);
    ec::Message openedFileChunk;
    if (!crypto.decryptFrom(fileEnvelope, bob, alicePeer, openedFileChunk) ||
        openedFileChunk.kind != "file-chunk" || openedFileChunk.fileTransferId != "transfer-test" ||
        openedFileChunk.fileName != "demo.bin" || openedFileChunk.fileChunkIndex != 0 ||
        openedFileChunk.fileChunkCount != 1 || openedFileChunk.fileChunkData != fileChunk.fileChunkData ||
        openedFileChunk.fileSha256 != fileChunk.fileSha256) {
        std::cerr << "file chunk E2EE roundtrip failed\n";
        return 8;
    }

    const auto cleanEnvelope = crypto.encryptFor(m, alice, bobPeer);
    const QJsonObject inner = ec::protocol::encryptedMessage(cleanEnvelope);
    auto relay = ec::protocol::relay(alice, bob.userId, inner, ec::TransportPolicy::Auto, 4);
    QJsonObject relayInner;
    if (!ec::protocol::verifyRelay(relay, &relayInner) || relayInner.value("messageId") != m.id) {
        std::cerr << "relay signature test failed\n";
        return 4;
    }
    relay["ttl"] = 2;
    if (!ec::protocol::verifyRelay(relay, nullptr)) {
        std::cerr << "relay ttl forwarding test failed\n";
        return 5;
    }
    relay["targetId"] = QStringLiteral("tampered-target");
    if (ec::protocol::verifyRelay(relay, nullptr)) {
        std::cerr << "relay tamper test failed\n";
        return 6;
    }

    std::cout << "EChat crypto v2 + mesh protocol v6 self-test: OK\n";
    return 0;
}
