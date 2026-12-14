#pragma once

#include "core/Types.h"
#include <QMainWindow>

class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;
class QPoint;
class QWidget;

namespace ec {
class ChatHistoryView;
class BluetoothTransport;
class ConversationManager;
class CryptoEngine;
class PeerManager;
class TransportManager;

class FullMainWindow : public QMainWindow {
    Q_OBJECT
public:
    FullMainWindow(const LocalIdentity &identity,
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
    void requestLightMode(const QString &conversationId);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void applyTheme();
    void refreshConversations();
    void scheduleNetworkRefresh();
    bool networkRefreshPending_ = false;
    void refreshMessages();
    void refreshHeader();
    void refreshDetails();
    void refreshTransfers();
    void refreshRouteStatus();
    void selectConversation(const QString &id);
    void setConversationFilter(int mode);
    void openConversationContextMenu(const QPoint &pos);
    void loadDraftForCurrentConversation();

    void createDirectChat();
    void createGroup();
    void manageCurrentGroup();
    void openAccountSettings();
    void openBluetoothScanner();
    void sendFileFromDialog();
    bool sendFilePath(const QString &path);
    void openFileFromLink(const QString &transferId);
    void beginReply(const QString &messageId);
    void cancelReply();
    void editMessageFromLink(const QString &messageId);
    void deleteMessageFromLink(const QString &messageId);
    TransportPolicy selectedPolicy() const;

    LocalIdentity identity_;
    CryptoEngine &crypto_;
    PeerManager &peers_;
    ConversationManager &conversations_;
    TransportManager &transports_;
    BluetoothTransport &bluetooth_;

    QString currentConversationId_;
    int conversationFilter_ = 0; // 0 all, 1 direct, 2 group

    QListWidget *conversationList_ = nullptr;
    QListWidget *membersList_ = nullptr;
    QListWidget *transfersList_ = nullptr;
    ChatHistoryView *messages_ = nullptr;
    QLineEdit *messageEdit_ = nullptr;
    QLineEdit *searchEdit_ = nullptr;
    QComboBox *policyBox_ = nullptr;
    QLabel *conversationTitle_ = nullptr;
    QLabel *conversationSubtitle_ = nullptr;
    QLabel *userLabel_ = nullptr;
    QLabel *routeLabel_ = nullptr;
    QLabel *securityLabel_ = nullptr;
    QLabel *queueLabel_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *detailsTitle_ = nullptr;
    QWidget *replyBar_ = nullptr;
    QLabel *replyLabel_ = nullptr;
    QString replyToMessageId_;
    QPushButton *manageGroupButton_ = nullptr;
    QPushButton *allFilterButton_ = nullptr;
    QPushButton *directFilterButton_ = nullptr;
    QPushButton *groupFilterButton_ = nullptr;
};

} // namespace ec
