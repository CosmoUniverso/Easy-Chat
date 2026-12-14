#pragma once

#include "core/Types.h"
#include <QMainWindow>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTextBrowser;
class QPushButton;
class QDialog;
class QWidget;

namespace ec {
class ChatHistoryView;
class BluetoothTransport;
class ConversationManager;
class CryptoEngine;
class PeerManager;
class TransportManager;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(const LocalIdentity &identity,
               CryptoEngine &crypto,
               PeerManager &peers,
               ConversationManager &conversations,
               TransportManager &transports,
               BluetoothTransport &bluetooth,
               QWidget *parent = nullptr);

    QString currentConversationId() const { return currentConversationId_; }
    void activateConversation(const QString &id);
    void confirmVisibleConversation(bool receiptsEnabled);

signals:
    void requestFullMode(const QString &conversationId);

private:
    void applyTheme();
    void refreshConversations();
    void scheduleNetworkRefresh();
    bool networkRefreshPending_ = false;
    void selectConversation(const QString &id);
    void refreshMessages();
    void refreshRouteStatus();
    void refreshHeader();
    void openBluetoothScanner();
    void sendFileFromDialog();
    void openFileFromLink(const QString &transferId);
    void createGroup();
    void createDirectChat();
    void manageCurrentGroup();
    void openAccountSettings();
    void beginReply(const QString &messageId);
    void cancelReply();
    void editMessageFromLink(const QString &messageId);
    void deleteMessageFromLink(const QString &messageId);
    void openStealthMode();
    void refreshStealthMode();
    TransportPolicy selectedPolicy() const;

    LocalIdentity identity_;
    CryptoEngine &crypto_;
    PeerManager &peers_;
    ConversationManager &conversations_;
    TransportManager &transports_;
    BluetoothTransport &bluetooth_;

    QString currentConversationId_;
    QListWidget *conversationList_ = nullptr;
    ChatHistoryView *messages_ = nullptr;
    QLineEdit *messageEdit_ = nullptr;
    QLineEdit *searchEdit_ = nullptr;
    QComboBox *policyBox_ = nullptr;
    QLabel *routeLabel_ = nullptr;
    QLabel *securityLabel_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *conversationTitle_ = nullptr;
    QLabel *userLabel_ = nullptr;
    QWidget *replyBar_ = nullptr;
    QLabel *replyLabel_ = nullptr;
    QString replyToMessageId_;
    QPushButton *groupManageButton_ = nullptr;
    QDialog *stealthDialog_ = nullptr;
    QLabel *stealthTitle_ = nullptr;
    ChatHistoryView *stealthMessages_ = nullptr;
    QLineEdit *stealthMessageEdit_ = nullptr;
};

} // namespace ec
