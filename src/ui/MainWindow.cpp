#include "ui/ConversationListView.h"
#include "ui/DeviceDiscovery.h"
#include "ui/ComposerSend.h"
#include "ui/ChatHistoryView.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include "ui/MainWindow.h"
#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "crypto/CryptoEngine.h"
#include "transport/TransportManager.h"
#include "transport/bluetooth/BluetoothTransport.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFileDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTimer>
#include <QKeySequence>
#include <algorithm>
#include <QVBoxLayout>

namespace ec {
namespace {

QString humanBytes(qint64 bytes) {
    if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024) return QStringLiteral("%1 KiB").arg(bytes / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MiB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
}

QString messagePreview(const Message &message) {
    if (message.kind == QStringLiteral("file"))
        return QStringLiteral("📎 %1").arg(message.fileName.isEmpty() ? QStringLiteral("file") : message.fileName);
    return message.text.simplified();
}

} // namespace

MainWindow::MainWindow(const LocalIdentity &identity, CryptoEngine &crypto, PeerManager &peers,
                       ConversationManager &conversations, TransportManager &transports,
                       BluetoothTransport &bluetooth, QWidget *parent)
    : QMainWindow(parent), identity_(identity), crypto_(crypto), peers_(peers), conversations_(conversations),
      transports_(transports), bluetooth_(bluetooth) {
    setWindowTitle(QCoreApplication::translate("EChat", "EChat Light — Easy Chat"));
    resize(1220, 760);
    setMinimumSize(900, 580);

    auto *central = new QWidget(this);
    auto *outer = new QHBoxLayout(central);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto *sidebar = new QWidget;
    sidebar->setObjectName("sidebar");
    sidebar->setMinimumWidth(310);
    sidebar->setMaximumWidth(390);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(18, 18, 18, 18);
    side->setSpacing(10);

    auto *brandRow = new QHBoxLayout;
    auto *brand = new QLabel("EChat"); brand->setObjectName("brand");
    userLabel_ = new QLabel(QStringLiteral("@%1").arg(identity_.username)); userLabel_->setObjectName("mutedLabel");
    auto *accountButton = new QPushButton(QCoreApplication::translate("EChat", "Account"));
    accountButton->setObjectName("headerActionButton");
    brandRow->addWidget(brand); brandRow->addStretch(); brandRow->addWidget(userLabel_); brandRow->addWidget(accountButton);
    side->addLayout(brandRow);

    searchEdit_ = new QLineEdit;
    searchEdit_->setPlaceholderText(QCoreApplication::translate("EChat", "Cerca conversazioni"));
    searchEdit_->setObjectName("searchBox");
    side->addWidget(searchEdit_);

    auto *actions = new QHBoxLayout;
    auto *newChatButton = new QPushButton(QCoreApplication::translate("EChat", "+ Chat"));
    auto *groupButton = new QPushButton(QCoreApplication::translate("EChat", "+ Gruppo"));
    newChatButton->setObjectName("secondaryButton"); groupButton->setObjectName("secondaryButton");
    actions->addWidget(newChatButton); actions->addWidget(groupButton);
    side->addLayout(actions);

    conversationList_ = new QListWidget;
    conversationList_->setObjectName("conversationList");
    conversationList_->setSpacing(3);
    side->addWidget(conversationList_, 1);

    auto *scanButton = new QPushButton(QCoreApplication::translate("EChat", "Dispositivi e connessioni"));
    scanButton->setObjectName("primaryButton");
    side->addWidget(scanButton);

    auto *main = new QWidget;
    main->setObjectName("chatPanel");
    auto *right = new QVBoxLayout(main);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);

    auto *chatHeader = new QWidget; chatHeader->setObjectName("chatHeader");
    auto *headerLayout = new QVBoxLayout(chatHeader);
    headerLayout->setContentsMargins(22, 14, 22, 12);
    headerLayout->setSpacing(4);
    auto *titleRow = new QHBoxLayout;
    conversationTitle_ = new QLabel(QCoreApplication::translate("EChat", "Seleziona una conversazione"));
    conversationTitle_->setObjectName("conversationTitle");
    policyBox_ = new QComboBox;
    policyBox_->addItem(QCoreApplication::translate("EChat", "Auto"), static_cast<int>(TransportPolicy::Auto));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo Bluetooth"), static_cast<int>(TransportPolicy::BluetoothOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo LAN"), static_cast<int>(TransportPolicy::LanOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo Internet"), static_cast<int>(TransportPolicy::InternetOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci Bluetooth"), static_cast<int>(TransportPolicy::PreferBluetooth));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci LAN"), static_cast<int>(TransportPolicy::PreferLan));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci Internet"), static_cast<int>(TransportPolicy::PreferInternet));
    policyBox_->setObjectName("policyBox");
    groupManageButton_ = new QPushButton(QCoreApplication::translate("EChat", "Gestisci gruppo"));
    groupManageButton_->setObjectName("headerActionButton");
    groupManageButton_->setVisible(false);
    auto *fullButton = new QPushButton(QCoreApplication::translate("EChat", "Full UI"));
    fullButton->setObjectName("headerActionButton");
    fullButton->setToolTip(QCoreApplication::translate("EChat", "Passa all'interfaccia completa"));
    auto *stealthButton = new QPushButton(QCoreApplication::translate("EChat", "Stealth"));
    stealthButton->setObjectName("headerActionButton");
    stealthButton->setToolTip(QCoreApplication::translate("EChat", "Modalita' compatta · Ctrl+Shift+S"));
    titleRow->addWidget(conversationTitle_); titleRow->addStretch(); titleRow->addWidget(groupManageButton_); titleRow->addWidget(fullButton); titleRow->addWidget(stealthButton); titleRow->addWidget(policyBox_);
    routeLabel_ = new QLabel(QCoreApplication::translate("EChat", "Nessuna route")); routeLabel_->setObjectName("routeLabel");
    securityLabel_ = new QLabel(QCoreApplication::translate("EChat", "E2EE v2 · Ed25519 + X25519 + XChaCha20-Poly1305"));
    securityLabel_->setObjectName("securityLabel");
    headerLayout->addLayout(titleRow); headerLayout->addWidget(routeLabel_); headerLayout->addWidget(securityLabel_);
    right->addWidget(chatHeader);

    messages_ = new ChatHistoryView;
    messages_->setObjectName("messages");
    messages_->setOpenLinks(false);
    messages_->setOpenExternalLinks(false);
    right->addWidget(messages_, 1);

    auto *composerBox = new QWidget; composerBox->setObjectName("composerBox");
    auto *composerColumn = new QVBoxLayout(composerBox);
    composerColumn->setContentsMargins(18, 10, 18, 14);
    composerColumn->setSpacing(7);

    replyBar_ = new QWidget;
    replyBar_->setObjectName(QStringLiteral("replyBar"));
    auto *replyLayout = new QHBoxLayout(replyBar_);
    replyLayout->setContentsMargins(9, 6, 7, 6);
    replyLabel_ = new QLabel;
    replyLabel_->setObjectName(QStringLiteral("replyLabel"));
    auto *cancelReplyButton = new QPushButton(QStringLiteral("×"));
    cancelReplyButton->setObjectName(QStringLiteral("replyCancel"));
    cancelReplyButton->setFixedSize(26, 24);
    replyLayout->addWidget(replyLabel_, 1);
    replyLayout->addWidget(cancelReplyButton);
    replyBar_->setVisible(false);
    composerColumn->addWidget(replyBar_);

    auto *composer = new QHBoxLayout;
    composer->setContentsMargins(0, 0, 0, 0);
    messageEdit_ = new QLineEdit;
    messageEdit_->setPlaceholderText(QCoreApplication::translate("EChat", "Scrivi un messaggio..."));
    messageEdit_->setObjectName("messageEdit");
    auto *attachButton = new QPushButton(QStringLiteral("📎")); attachButton->setObjectName("secondaryButton");
    attachButton->setToolTip(QCoreApplication::translate("EChat", "Allega file · max 64 MiB"));
    auto *sendButton = new QPushButton(QCoreApplication::translate("EChat", "Invia")); sendButton->setObjectName("sendButton");
    composer->addWidget(attachButton); composer->addWidget(messageEdit_, 1); composer->addWidget(sendButton);
    composerColumn->addLayout(composer);
    right->addWidget(composerBox);

    statusLabel_ = new QLabel(QCoreApplication::translate("EChat", "Avvio..."));
    statusLabel_->setObjectName("statusBarLabel");
    statusLabel_->setContentsMargins(18, 5, 18, 5);
    right->addWidget(statusLabel_);

    outer->addWidget(sidebar);
    outer->addWidget(main, 1);
    setCentralWidget(central);
    applyTheme();

    connect(scanButton, &QPushButton::clicked, this, &MainWindow::openBluetoothScanner);
    connect(attachButton, &QPushButton::clicked, this, &MainWindow::sendFileFromDialog);
    connect(accountButton, &QPushButton::clicked, this, &MainWindow::openAccountSettings);
    connect(cancelReplyButton, &QPushButton::clicked, this, &MainWindow::cancelReply);
    connect(fullButton, &QPushButton::clicked, this, [this] { emit requestFullMode(currentConversationId_); });
    connect(stealthButton, &QPushButton::clicked, this, &MainWindow::openStealthMode);
    auto *stealthShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), this);
    connect(stealthShortcut, &QShortcut::activated, this, &MainWindow::openStealthMode);
    auto *fileShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")), this);
    connect(fileShortcut, &QShortcut::activated, this, &MainWindow::sendFileFromDialog);
    connect(groupManageButton_, &QPushButton::clicked, this, &MainWindow::manageCurrentGroup);
    connect(groupButton, &QPushButton::clicked, this, &MainWindow::createGroup);
    connect(newChatButton, &QPushButton::clicked, this, &MainWindow::createDirectChat);
    connect(searchEdit_, &QLineEdit::textChanged, this, [this] { refreshConversations(); });
    connect(policyBox_, &QComboBox::currentIndexChanged, this, [this] {
        refreshRouteStatus();
        if (!currentConversationId_.isEmpty())
            conversations_.retryQueuedMessages(currentConversationId_, selectedPolicy());
    });
    new ComposerSend(messageEdit_, sendButton, [this] {
        if (currentConversationId_.isEmpty()) return;
        const QString text = messageEdit_->text().trimmed();
        if (text.isEmpty()) return;
        const auto id = currentConversationId_;
        if (!conversations_.sendMessage(id, text, selectedPolicy(), replyToMessageId_)) return;
        conversations_.setConversationDraft(id, QString{});
        if (currentConversationId_ != id) return;
        { const QSignalBlocker blocker(messageEdit_); messageEdit_->clear(); }
        cancelReply();
        messages_->followLatest();
        scheduleNetworkRefresh();
    });
    connect(messageEdit_, &QLineEdit::textChanged, this, [this](const QString &text) {
        if (!currentConversationId_.isEmpty()) conversations_.setConversationDraft(currentConversationId_, text);
    });
    connect(conversationList_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current) {
        if (!current) return;
        const QString id = current->data(Qt::UserRole).toString();
        QTimer::singleShot(0, this, [this, id] {
            const auto *selected = conversationList_->currentItem();
            if (selected && selected->data(Qt::UserRole).toString() == id) selectConversation(id);
        });
    });
    connect(messages_, &QTextBrowser::anchorClicked, this, [this](const QUrl &url) {
        const QString raw = url.toString();
        const QString deletePrefix = QStringLiteral("echat-delete:");
        const QString editPrefix = QStringLiteral("echat-edit:");
        const QString replyPrefix = QStringLiteral("echat-reply:");
        const QString jumpPrefix = QStringLiteral("echat-jump:");
        const QString openFilePrefix = QStringLiteral("echat-openfile:");
        if (raw.startsWith(deletePrefix)) deleteMessageFromLink(raw.mid(deletePrefix.size()));
        else if (raw.startsWith(editPrefix)) editMessageFromLink(raw.mid(editPrefix.size()));
        else if (raw.startsWith(replyPrefix)) beginReply(raw.mid(replyPrefix.size()));
        else if (raw.startsWith(jumpPrefix)) messages_->jumpToMessage(raw.mid(jumpPrefix.size()));
        else if (raw.startsWith(openFilePrefix)) openFileFromLink(raw.mid(openFilePrefix.size()));
    });
    connect(&conversations_, &ConversationManager::conversationUpdated, this, [this](const Conversation &c) {
        Q_UNUSED(c);
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::messageAdded, this, [this](const Message &m) {
        Q_UNUSED(m);
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::messageUpdated, this, [this](const Message &) {
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::fileTransferUpdated, this, [this](const QString &) {
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::conversationLocalStateChanged, this, [this](const QString &) {
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::messageRemoved, this, [this](const QString &, const QString &messageId) {
        if (messageId == replyToMessageId_) cancelReply();
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::localUsernameChanged, this, [this](const QString &username) {
        identity_.username = username;
        userLabel_->setText(QStringLiteral("@%1").arg(username));
        statusLabel_->setText(QCoreApplication::translate("EChat", "Username aggiornato: @%1").arg(username));
    });
    connect(&peers_, &PeerManager::peerUpdated, this, [this](const Peer &) { scheduleNetworkRefresh(); });
    connect(&peers_, &PeerManager::securityWarning, this, [this](const QString &warning) {
        statusLabel_->setText(warning); QMessageBox::warning(this, QCoreApplication::translate("EChat", "EChat — sicurezza"), warning);
    });
    connect(&transports_, &TransportManager::statusMessage, statusLabel_, &QLabel::setText);
    connect(&conversations_, &ConversationManager::deliveryInfo, this, [this](const QString &, const QString &info) {
        statusLabel_->setText(info); scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::reliabilityStateChanged, this, [this] {
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::protocolError, this, [this](const QString &error) { statusLabel_->setText(error); });
    connect(&bluetooth_, &BluetoothTransport::connectionChanged, this, [this](const QString &, bool) { refreshRouteStatus(); });

    refreshConversations();
}

void MainWindow::applyTheme() {
    setStyleSheet(R"(
        QMainWindow, #chatPanel { background:#111318; color:#e9edf3; }
        #sidebar { background:#181b22; border-right:1px solid #2a2f39; }
        #brand { font-size:24px; font-weight:800; color:#ffffff; }
        #mutedLabel, #routeLabel, #securityLabel, #statusBarLabel { color:#9ca6b5; }
        #conversationTitle { font-size:18px; font-weight:700; color:#f7f9fc; }
        #chatHeader { background:#151820; border-bottom:1px solid #292e38; }
        #composerBox { background:#151820; border-top:1px solid #292e38; }
        #replyBar { background:#202631; border:1px solid #343c49; border-left:3px solid #6d78ff; border-radius:8px; }
        #replyLabel { color:#cbd3df; font-size:11px; }
        #replyCancel { background:transparent; color:#aeb7c5; border:none; border-radius:6px; padding:0; font-size:16px; }
        #replyCancel:hover { background:#303743; color:#ffffff; }
        #statusBarLabel { background:#101217; font-size:11px; }
        QLineEdit, QComboBox { background:#222630; color:#eef2f7; border:1px solid #323844; border-radius:9px; padding:9px 11px; selection-background-color:#5865f2; }
        #searchBox { background:#20242c; }
        #messageEdit { font-size:14px; padding:11px 13px; }
        QListWidget { background:transparent; color:#dfe4eb; border:none; outline:none; }
        QListWidget::item { padding:12px 10px; border-radius:9px; }
        QListWidget::item:hover { background:#222731; }
        QListWidget::item:selected { background:#2b3240; color:#ffffff; }
        QTextBrowser#messages { background:#111318; color:#e9edf3; border:none; padding:14px; }
        QPushButton { border:none; border-radius:9px; padding:9px 13px; font-weight:600; }
        #primaryButton, #sendButton { background:#5865f2; color:white; }
        #primaryButton:hover, #sendButton:hover { background:#6874f5; }
        #secondaryButton, #headerActionButton { background:#252a34; color:#e7ebf1; }
        #secondaryButton:hover, #headerActionButton:hover { background:#303641; }
        #headerActionButton { padding:7px 10px; font-size:12px; }
        #stealthRoot { background:#111318; border:1px solid #303641; }
        #stealthTitle { color:#cdd4df; font-size:12px; font-weight:700; }
        #stealthMessages { background:#151820; color:#e9edf3; border:1px solid #292e38; border-radius:8px; padding:6px; }
        #stealthExpand { background:#252a34; color:#e7ebf1; min-width:34px; max-width:34px; padding:8px 0; }
        #stealthExpand:hover { background:#303641; }
        #policyBox { min-width:170px; }

        QDialog { background:#151820; color:#e9edf3; }
        QDialog QLabel { background:transparent; color:#e9edf3; }
        QDialog QLineEdit, QDialog QComboBox, QDialog QListWidget {
            background:#222630;
            color:#eef2f7;
            border:1px solid #323844;
            border-radius:9px;
            padding:9px 11px;
        }
        QDialog QListWidget::item { color:#e9edf3; padding:10px; border-radius:8px; }
        QDialog QListWidget::item:hover { background:#252b36; }
        QDialog QListWidget::item:selected { background:#2f3850; color:#ffffff; }
        QDialog QPushButton {
            background:#252a34;
            color:#f1f4f8;
            border:1px solid #343a46;
            border-radius:9px;
            padding:9px 14px;
        }
        QDialog QPushButton:hover { background:#303641; }
        QDialog QPushButton:default {
            background:#5865f2;
            color:#ffffff;
            border-color:#5865f2;
        }
        QDialogButtonBox { background:transparent; }
    )");
}

TransportPolicy MainWindow::selectedPolicy() const {
    return static_cast<TransportPolicy>(policyBox_->currentData().toInt());
}

void MainWindow::scheduleNetworkRefresh() {
    if (networkRefreshPending_) return;
    networkRefreshPending_ = true;
    QTimer::singleShot(35, this, [this] {
        networkRefreshPending_ = false;
        refreshConversations();
        refreshHeader();
        refreshMessages();
        refreshStealthMode();
        refreshRouteStatus();
    });
}

void MainWindow::refreshConversations() {
    const QString selected=currentConversationId_;
    const QString filter=searchEdit_?searchEdit_->text().trimmed():QString();
    QList<ConversationRow> rows;
    auto list=conversations_.conversations();
    std::sort(list.begin(), list.end(), [this](const Conversation &a,const Conversation &b){
        const bool pa=conversations_.conversationPinned(a.id), pb=conversations_.conversationPinned(b.id);
        if(pa!=pb) return pa>pb;
        const qint64 ta=conversations_.lastActivityMs(a.id), tb=conversations_.lastActivityMs(b.id);
        if(ta!=tb) return ta>tb;
        return a.name.toLower()<b.name.toLower();
    });
    for (const auto &c:list) {
        QString title=c.name; if (title.isEmpty()) title=c.id.left(8);
        if (!filter.isEmpty() && !title.contains(filter,Qt::CaseInsensitive)) continue;
        const QString prefix=c.type==ConversationType::Group?QStringLiteral("#  "):QStringLiteral("●  ");
        const QString pin=conversations_.conversationPinned(c.id)?QStringLiteral("★ "):QString();
        const int unread=conversations_.unreadCount(c.id);
        const QString badge=unread>0?QStringLiteral("  [%1]").arg(unread):QString();
        rows.append({c.id, pin+prefix+title+badge, {}, 0});
    }
    reconcileConversationRows(conversationList_, rows, selected);
}

void MainWindow::confirmVisibleConversation(bool receiptsEnabled) {
    if (QGuiApplication::applicationState() != Qt::ApplicationActive || currentConversationId_.isEmpty() || networkRefreshPending_) return;
    if (isVisible() && !isMinimized() && isActiveWindow() && messages_->readyAtBottom(currentConversationId_))
        conversations_.markConversationViewed(currentConversationId_, selectedPolicy(), receiptsEnabled);
    // Stealth displays only three messages, so do not mark the entire conversation read.
}

void MainWindow::activateConversation(const QString &id) {
    if (id.isEmpty()) return;
    selectConversation(id);
}

void MainWindow::selectConversation(const QString &id) {
    if (id != currentConversationId_) cancelReply();
    currentConversationId_=id;
    if (messageEdit_) {
        const QSignalBlocker blocker(messageEdit_);
        messageEdit_->setText(conversations_.conversationDraft(id));
    }
    refreshHeader(); refreshMessages(); refreshStealthMode(); refreshRouteStatus(); messageEdit_->setFocus();
}

void MainWindow::refreshHeader() {
    if (currentConversationId_.isEmpty()) {
        conversationTitle_->setText(QCoreApplication::translate("EChat", "Seleziona una conversazione"));
        groupManageButton_->setVisible(false);
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · Ed25519 + X25519 + XChaCha20-Poly1305"));
        return;
    }
    const auto c=conversations_.conversation(currentConversationId_);
    conversationTitle_->setText(c.type==ConversationType::Group?QStringLiteral("# %1").arg(c.name):c.name);
    groupManageButton_->setVisible(c.type==ConversationType::Group);
    securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · Ed25519 + X25519 + XChaCha20-Poly1305"));
    if (c.type==ConversationType::Group) {
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · fan-out cifrato · mesh P2P · %1 membri").arg(c.memberIds.size()));
        return;
    }
    for (const auto &id:c.memberIds) {
        if (id==identity_.userId || !peers_.hasPeer(id)) continue;
        const auto p=peers_.peer(id);
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · fingerprint %1").arg(p.identityFingerprint.isEmpty()?QCoreApplication::translate("EChat", "non disponibile"):p.identityFingerprint));
        return;
    }
}

void MainWindow::refreshMessages() {
    if (currentConversationId_.isEmpty()) { messages_->setHistory(QString{}, QString{}); return; }
    QString html=QStringLiteral("<html><body style='font-family:sans-serif;background:#111318;color:#e9edf3;'>");
    for (const auto &m:conversations_.messages(currentConversationId_)) {
        const bool mine=m.senderId==identity_.userId;
        QString sender=mine?QCoreApplication::translate("EChat", "Tu"):m.senderId;
        if (peers_.hasPeer(m.senderId)) sender=peers_.peer(m.senderId).username;
        const QString time=QDateTime::fromMSecsSinceEpoch(m.timestampMs).toLocalTime().toString("HH:mm");
        const QString delivery=mine?conversations_.deliveryIndicator(m.id):QString();
        QString meta=delivery.isEmpty()?time:QStringLiteral("%1 · %2").arg(time).arg(delivery);
        const bool read = mine && conversations_.allRecipientsRead(m.id);
        if (m.editedAtMs > 0) meta += QCoreApplication::translate("EChat", " · modificato");
        QString metaHtml = meta.toHtmlEscaped();
        if (read) metaHtml.replace(delivery.toHtmlEscaped(), QStringLiteral("<span style='color:#63d8ff;'>%1</span>").arg(delivery.toHtmlEscaped()));
        const QString align=mine?QStringLiteral("right"):QStringLiteral("left");
        const QString bg=mine?QStringLiteral("#3d4f9f"):QStringLiteral("#222731");
        QString actions = QCoreApplication::translate("EChat", " · <a href=\"echat-reply:%1\" style=\"color:#d9ddff;text-decoration:none;\">Rispondi</a>")
                              .arg(m.id.toHtmlEscaped());
        if (mine) {
            if (m.kind == QStringLiteral("text"))
                actions += QCoreApplication::translate("EChat", " · <a href=\"echat-edit:%1\" style=\"color:#d9ddff;text-decoration:none;\">Modifica</a>")
                               .arg(m.id.toHtmlEscaped());
            actions += QCoreApplication::translate("EChat", " · <a href=\"echat-delete:%1\" style=\"color:#d9ddff;text-decoration:none;\">Elimina</a>")
                           .arg(m.id.toHtmlEscaped());
        }

        QString replyBlock;
        if (!m.replyToMessageId.isEmpty()) {
            const Message quoted = conversations_.message(m.replyToMessageId);
            if (!quoted.id.isEmpty() && quoted.conversationId == currentConversationId_) {
                QString quotedSender = quoted.senderId == identity_.userId ? QCoreApplication::translate("EChat", "Tu") : quoted.senderId;
                if (peers_.hasPeer(quoted.senderId)) quotedSender = peers_.peer(quoted.senderId).username;
                QString quotedText = messagePreview(quoted);
                if (quotedText.size() > 110) quotedText = quotedText.left(107) + QStringLiteral("...");
                replyBlock = QStringLiteral(
                    "<div style='background:#191d24;border-left:3px solid #7b84ff;border-radius:6px;padding:5px 7px;margin-bottom:6px;'>"
                    "<a href=\"echat-jump:%1\" style=\"color:#cbd2ff;text-decoration:none;\"><b>%2</b> · %3</a></div>")
                    .arg(quoted.id.toHtmlEscaped(), quotedSender.toHtmlEscaped(), quotedText.toHtmlEscaped());
            } else {
                replyBlock = QStringLiteral("<div style='color:#929baa;font-size:11px;margin-bottom:5px;'>↪ messaggio originale non disponibile</div>");
            }
        }

        QString body;
        if (m.kind == QStringLiteral("file")) {
            const FileTransfer transfer = conversations_.fileTransfer(m.fileTransferId);
            const QString transferStatus = conversations_.fileTransferStatus(m.fileTransferId);
            const bool canOpen = !transfer.id.isEmpty() && !transfer.localPath.isEmpty() &&
                                 (transfer.direction == FileTransferDirection::Outgoing || transfer.state == QStringLiteral("received"));
            const QString openAction = canOpen
                ? QCoreApplication::translate("EChat", " · <a href=\"echat-openfile:%1\" style=\"color:#d9ddff;text-decoration:none;\">Apri</a>").arg(m.fileTransferId.toHtmlEscaped())
                : QString();
            body = QStringLiteral("<b>📎 %1</b><br><span style='color:#aeb7c5;font-size:12px;'>%2 · %3%4</span>")
                       .arg(m.fileName.toHtmlEscaped(), humanBytes(m.fileSize), transferStatus.toHtmlEscaped(), openAction);
        } else {
            body=m.text.toHtmlEscaped();
            body.replace("\n","<br>");
        }
        html += QStringLiteral("<a name=\"%7\"></a><div style='text-align:%1;margin:9px 4px;'>"
                               "<div style='display:inline-block;max-width:72%;background:%2;border-radius:12px;padding:9px 12px;text-align:left;'>"
                               "<div style='font-size:11px;color:#aeb7c5;margin-bottom:4px;'><b>%3</b> · %4%6</div>"
                               "%5<div style='font-size:14px;'>%8</div></div></div>")
                    .arg(align, bg, sender.toHtmlEscaped(), metaHtml, replyBlock, actions,
                         m.id.toHtmlEscaped(), body);
    }
    html += "</body></html>"; messages_->setHistory(currentConversationId_, html);
}

void MainWindow::refreshRouteStatus() {
    if (currentConversationId_.isEmpty()) { routeLabel_->setText(QCoreApplication::translate("EChat", "Nessuna route")); return; }
    const auto c=conversations_.conversation(currentConversationId_);
    int recipients=0,bt=0,lan=0,net=0,mesh=0;
    const auto policy=selectedPolicy();
    for (const auto &id:c.memberIds) {
        if (id==identity_.userId || !peers_.hasPeer(id)) continue; ++recipients;
        const auto r=transports_.routesFor(peers_.peer(id)); bt+=r.bluetooth; lan+=r.lan; net+=r.internet;
        if (!r.bluetooth && !r.lan && !r.internet && conversations_.relayPossible(id,policy)) ++mesh;
    }
    routeLabel_->setText(QCoreApplication::translate("EChat", "Bluetooth %1/%5   ·   LAN %2/%5   ·   Internet %3/%5   ·   Relay P2P %4/%5   ·   policy: %6   ·   %7")
                         .arg(bt).arg(lan).arg(net).arg(mesh).arg(recipients).arg(policyBox_->currentText()).arg(conversations_.reliabilitySummary()));
}

void MainWindow::openStealthMode() {
    cancelReply();
    if (currentConversationId_.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("EChat"),
                                 QCoreApplication::translate("EChat", "Seleziona prima una conversazione da usare in modalita' Stealth."));
        return;
    }

    if (!stealthDialog_) {
        stealthDialog_ = new QDialog(nullptr, Qt::Tool | Qt::WindowStaysOnTopHint);
        stealthDialog_->setWindowTitle(QCoreApplication::translate("EChat", "EChat Stealth"));
        stealthDialog_->setObjectName(QStringLiteral("stealthRoot"));
        stealthDialog_->setModal(false);
        stealthDialog_->resize(520, 190);
        stealthDialog_->setMinimumSize(380, 145);
        stealthDialog_->setStyleSheet(styleSheet());

        auto *layout = new QVBoxLayout(stealthDialog_);
        layout->setContentsMargins(10, 9, 10, 10);
        layout->setSpacing(7);

        auto *top = new QHBoxLayout;
        stealthTitle_ = new QLabel;
        stealthTitle_->setObjectName(QStringLiteral("stealthTitle"));
        auto *expandButton = new QPushButton(QStringLiteral("↗"));
        expandButton->setObjectName(QStringLiteral("stealthExpand"));
        expandButton->setAutoDefault(false);
        expandButton->setDefault(false);
        expandButton->setToolTip(QCoreApplication::translate("EChat", "Torna alla finestra completa"));
        top->addWidget(stealthTitle_, 1);
        top->addWidget(expandButton);
        layout->addLayout(top);

        stealthMessages_ = new ChatHistoryView;
        stealthMessages_->setObjectName(QStringLiteral("stealthMessages"));
        stealthMessages_->setOpenLinks(false);
        stealthMessages_->setOpenExternalLinks(false);
        stealthMessages_->setMinimumHeight(68);
        stealthMessages_->setMaximumHeight(88);
        layout->addWidget(stealthMessages_, 1);

        auto *composer = new QHBoxLayout;
        stealthMessageEdit_ = new QLineEdit;
        stealthMessageEdit_->setPlaceholderText(QCoreApplication::translate("EChat", "Scrivi..."));
        stealthMessageEdit_->setObjectName(QStringLiteral("messageEdit"));
        auto *sendButton = new QPushButton(QCoreApplication::translate("EChat", "Invia"));
        sendButton->setObjectName(QStringLiteral("sendButton"));
        composer->addWidget(stealthMessageEdit_, 1);
        composer->addWidget(sendButton);
        layout->addLayout(composer);

        new ComposerSend(stealthMessageEdit_, sendButton, [this] {
            if (currentConversationId_.isEmpty() || !stealthMessageEdit_) return;
            const QString text = stealthMessageEdit_->text().trimmed();
            if (text.isEmpty()) return;
            const auto id = currentConversationId_;
            if (!conversations_.sendMessage(id, text, selectedPolicy(), replyToMessageId_)) return;
            conversations_.setConversationDraft(id, QString{});
            if (currentConversationId_ != id) return;
            { const QSignalBlocker blocker(stealthMessageEdit_); stealthMessageEdit_->clear(); }
            cancelReply();
            messages_->followLatest();
            stealthMessages_->followLatest();
            scheduleNetworkRefresh();
        });
        connect(stealthMessageEdit_, &QLineEdit::textChanged, stealthDialog_, [this](const QString &text) {
            if (!currentConversationId_.isEmpty()) conversations_.setConversationDraft(currentConversationId_, text);
        });
        connect(expandButton, &QPushButton::clicked, stealthDialog_, [this] { stealthDialog_->reject(); });
        connect(stealthDialog_, &QDialog::rejected, this, [this] {
            if (messageEdit_ && !currentConversationId_.isEmpty()) {
                const QSignalBlocker blocker(messageEdit_);
                messageEdit_->setText(conversations_.conversationDraft(currentConversationId_));
            }
            showNormal();
            raise();
            activateWindow();
            if (messageEdit_) messageEdit_->setFocus();
        });

        auto *exitShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), stealthDialog_);
        connect(exitShortcut, &QShortcut::activated, stealthDialog_, &QDialog::reject);
        auto *toggleShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+S")), stealthDialog_);
        connect(toggleShortcut, &QShortcut::activated, stealthDialog_, &QDialog::reject);
        connect(this, &QObject::destroyed, stealthDialog_, &QObject::deleteLater);
    }

    if (stealthMessageEdit_) {
        const QSignalBlocker blocker(stealthMessageEdit_);
        stealthMessageEdit_->setText(conversations_.conversationDraft(currentConversationId_));
    }
    refreshStealthMode();
    hide();
    stealthDialog_->show();
    stealthDialog_->raise();
    stealthDialog_->activateWindow();
    if (stealthMessageEdit_) stealthMessageEdit_->setFocus();
}

void MainWindow::refreshStealthMode() {
    if (!stealthDialog_ || !stealthMessages_ || !stealthTitle_ || currentConversationId_.isEmpty()) return;
    const Conversation c = conversations_.conversation(currentConversationId_);
    const QString name = c.type == ConversationType::Group ? QStringLiteral("# %1").arg(c.name) : c.name;
    stealthTitle_->setText(QStringLiteral("EChat · %1").arg(name.isEmpty() ? QCoreApplication::translate("EChat", "chat") : name));

    const auto all = conversations_.messages(currentConversationId_);
    QString html = QStringLiteral("<html><body style='font-family:sans-serif;background:#151820;color:#e9edf3;margin:2px;'>");
    const int first = qMax(0, all.size() - 3);
    for (int i = first; i < all.size(); ++i) {
        const auto &m = all.at(i);
        const bool mine = m.senderId == identity_.userId;
        QString sender = mine ? QCoreApplication::translate("EChat", "Tu") : m.senderId;
        if (peers_.hasPeer(m.senderId)) sender = peers_.peer(m.senderId).username;
        QString body = messagePreview(m);
        if (body.size() > 150) body = body.left(147) + QStringLiteral("...");
        const QString time = QDateTime::fromMSecsSinceEpoch(m.timestampMs).toLocalTime().toString(QStringLiteral("HH:mm"));
        const QString edited = m.editedAtMs > 0 ? QStringLiteral(" · mod.") : QString();
        html += QStringLiteral("<div style='margin:2px 1px;white-space:nowrap;overflow:hidden;'>"
                               "<span style='color:#9ca6b5;font-size:10px;'>%1 · %2%5</span> "
                               "<span style='font-size:12px;'><b>%3</b> %4</span></div>")
                    .arg(time.toHtmlEscaped(), sender.toHtmlEscaped(), mine ? QStringLiteral("→") : QStringLiteral("←"),
                         body.toHtmlEscaped(), edited);
    }
    if (all.isEmpty()) html += QCoreApplication::translate("EChat", "<div style='color:#9ca6b5;font-size:12px;'>Nessun messaggio ancora.</div>");
    html += QStringLiteral("</body></html>");
    stealthMessages_->setHistory(currentConversationId_, html);
}

void MainWindow::beginReply(const QString &messageId) {
    if (currentConversationId_.isEmpty() || messageId.isEmpty()) return;
    const Message target = conversations_.message(messageId);
    if (target.id.isEmpty() || target.conversationId != currentConversationId_) return;
    replyToMessageId_ = target.id;
    QString sender = target.senderId == identity_.userId ? QCoreApplication::translate("EChat", "Tu") : target.senderId;
    if (peers_.hasPeer(target.senderId)) sender = peers_.peer(target.senderId).username;
    QString preview = messagePreview(target);
    if (preview.size() > 100) preview = preview.left(97) + QStringLiteral("...");
    replyLabel_->setText(QCoreApplication::translate("EChat", "Rispondi a %1 · %2").arg(sender, preview));
    replyBar_->setVisible(true);
    messageEdit_->setFocus();
}

void MainWindow::cancelReply() {
    replyToMessageId_.clear();
    if (replyLabel_) replyLabel_->clear();
    if (replyBar_) replyBar_->setVisible(false);
}

void MainWindow::editMessageFromLink(const QString &messageId) {
    const Message original = conversations_.message(messageId);
    if (original.id.isEmpty() || original.senderId != identity_.userId) return;
    bool ok = false;
    const QString next = QInputDialog::getMultiLineText(
        this, QCoreApplication::translate("EChat", "Modifica messaggio"), QCoreApplication::translate("EChat", "Testo:"), original.text, &ok).trimmed();
    if (!ok || next.isEmpty() || next == original.text) return;
    if (!conversations_.editOwnMessage(messageId, next, selectedPolicy())) {
        QMessageBox::warning(this, QStringLiteral("EChat"), QCoreApplication::translate("EChat", "Impossibile modificare il messaggio."));
        return;
    }
    statusLabel_->setText(QCoreApplication::translate("EChat", "Messaggio modificato; aggiornamento E2EE accodato"));
    refreshMessages();
    refreshStealthMode();
}

void MainWindow::sendFileFromDialog() {
    if (currentConversationId_.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("EChat"), QStringLiteral("Seleziona prima una conversazione."));
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, QCoreApplication::translate("EChat", "Invia file con EChat"));
    if (path.isEmpty()) return;
    if (!conversations_.sendFile(currentConversationId_, path, selectedPolicy())) {
        QMessageBox::warning(this, QStringLiteral("EChat"),
                             QCoreApplication::translate("EChat", "Impossibile accodare il file. Il limite attuale è 64 MiB."));
        return;
    }
    statusLabel_->setText(QCoreApplication::translate("EChat", "File accodato · E2EE · resume automatico"));
    refreshMessages();
}

void MainWindow::openFileFromLink(const QString &transferId) {
    const FileTransfer transfer = conversations_.fileTransfer(transferId);
    if (transfer.id.isEmpty() || transfer.localPath.isEmpty()) return;
    if (transfer.direction == FileTransferDirection::Incoming && transfer.state != QStringLiteral("received")) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(transfer.localPath));
}

void MainWindow::openBluetoothScanner() {
    const auto peerId = discoverDevices(this, peers_, transports_, bluetooth_);
    if (peerId.isEmpty()) return;
    const auto id = conversations_.ensureDirectConversation(peerId);
    refreshConversations();
    selectConversation(id);
}
void MainWindow::createDirectChat() {
    QDialog dialog(this); dialog.setWindowTitle(QCoreApplication::translate("EChat", "Nuova chat EChat")); QVBoxLayout layout(&dialog); QListWidget peers;
    for (const auto &p:peers_.peers()) { auto *item=new QListWidgetItem(QStringLiteral("%1\n%2").arg(p.username).arg(p.identityFingerprint),&peers); item->setData(Qt::UserRole,p.userId); }
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel); layout.addWidget(&peers); layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept); connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted || !peers.currentItem()) return;
    const QString id=conversations_.ensureDirectConversation(peers.currentItem()->data(Qt::UserRole).toString()); refreshConversations(); selectConversation(id);
}

void MainWindow::createGroup() {
    QDialog dialog(this); dialog.setWindowTitle(QCoreApplication::translate("EChat", "Nuovo gruppo EChat")); QVBoxLayout layout(&dialog); QLineEdit name; name.setPlaceholderText(QCoreApplication::translate("EChat", "Nome gruppo"));
    QListWidget members; members.setSelectionMode(QAbstractItemView::MultiSelection);
    for(const auto &p:peers_.peers()){ auto *item=new QListWidgetItem(p.username.isEmpty()?p.userId:p.username,&members); item->setData(Qt::UserRole,p.userId); }
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel); layout.addWidget(&name); layout.addWidget(new QLabel(QCoreApplication::translate("EChat", "Membri"))); layout.addWidget(&members); layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept); connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted) return; QStringList ids; for(auto *item:members.selectedItems()) ids<<item->data(Qt::UserRole).toString();
    if(ids.isEmpty()){ QMessageBox::information(this,"EChat",QCoreApplication::translate("EChat", "Seleziona almeno un altro membro.")); return; }
    const QString id=conversations_.createGroup(name.text(),ids); refreshConversations(); selectConversation(id);
}

void MainWindow::manageCurrentGroup() {
    if (currentConversationId_.isEmpty()) return;
    const Conversation c = conversations_.conversation(currentConversationId_);
    if (c.type != ConversationType::Group) return;

    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Gestisci gruppo — %1").arg(c.name));
    dialog.resize(560, 620);
    auto *layout = new QVBoxLayout(&dialog);

    auto *nameLabel = new QLabel(QCoreApplication::translate("EChat", "Nome gruppo"));
    auto *nameEdit = new QLineEdit(c.name);
    nameEdit->setMaxLength(80);
    layout->addWidget(nameLabel);
    layout->addWidget(nameEdit);

    layout->addWidget(new QLabel(QCoreApplication::translate("EChat", "Membri attuali")));
    auto *currentMembers = new QListWidget;
    currentMembers->setSelectionMode(QAbstractItemView::NoSelection);
    for (const auto &id : c.memberIds) {
        QString label;
        if (id == identity_.userId) label = QCoreApplication::translate("EChat", "Tu (@%1)").arg(identity_.username);
        else if (peers_.hasPeer(id)) {
            const auto peer = peers_.peer(id);
            label = peer.username.isEmpty() ? peer.userId : QStringLiteral("@%1").arg(peer.username);
        } else label = id;
        auto *item = new QListWidgetItem(label, currentMembers);
        item->setToolTip(id);
    }
    layout->addWidget(currentMembers, 1);

    layout->addWidget(new QLabel(QCoreApplication::translate("EChat", "Aggiungi persone")));
    auto *available = new QListWidget;
    available->setSelectionMode(QAbstractItemView::MultiSelection);
    int availableCount = 0;
    for (const auto &peer : peers_.peers()) {
        if (c.memberIds.contains(peer.userId)) continue;
        auto *item = new QListWidgetItem(peer.username.isEmpty() ? peer.userId : QStringLiteral("@%1").arg(peer.username), available);
        item->setData(Qt::UserRole, peer.userId);
        item->setToolTip(peer.identityFingerprint);
        ++availableCount;
    }
    if (availableCount == 0) {
        auto *empty = new QListWidgetItem(QCoreApplication::translate("EChat", "Nessun altro peer conosciuto"), available);
        empty->setFlags(Qt::NoItemFlags);
    }
    layout->addWidget(available, 1);

    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    if (auto *save = buttons.button(QDialogButtonBox::Save)) save->setText(QCoreApplication::translate("EChat", "Salva"));
    layout->addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted) return;
    QStringList added;
    for (auto *item : available->selectedItems()) {
        const QString id = item->data(Qt::UserRole).toString();
        if (!id.isEmpty()) added << id;
    }
    if (conversations_.updateGroup(c.id, nameEdit->text(), added, selectedPolicy())) {
        statusLabel_->setText(QCoreApplication::translate("EChat", "Gruppo aggiornato"));
        refreshHeader(); refreshConversations(); refreshRouteStatus();
    } else {
        statusLabel_->setText(QCoreApplication::translate("EChat", "Nessuna modifica al gruppo"));
    }
}

void MainWindow::openAccountSettings() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Account EChat"));
    dialog.resize(560, 300);
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;

    auto *username = new QLineEdit(identity_.username);
    username->setMaxLength(48);
    auto *userId = new QLineEdit(identity_.userId);
    userId->setReadOnly(true);
    auto *fingerprint = new QLineEdit(crypto_.fingerprint(identity_.signingPublicKey, identity_.kxPublicKey));
    fingerprint->setReadOnly(true);
    form->addRow(QCoreApplication::translate("EChat", "Username"), username);
    form->addRow(QCoreApplication::translate("EChat", "User ID"), userId);
    form->addRow(QCoreApplication::translate("EChat", "Fingerprint"), fingerprint);
    layout->addLayout(form);

    auto *info = new QLabel(QCoreApplication::translate("EChat", "Cambiare username non cambia User ID, chiavi crittografiche o fingerprint."));
    info->setWordWrap(true);
    info->setObjectName("mutedLabel");
    layout->addWidget(info);
    layout->addStretch();

    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    if (auto *save = buttons.button(QDialogButtonBox::Save)) save->setText(QCoreApplication::translate("EChat", "Salva"));
    layout->addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    if (dialog.exec() != QDialog::Accepted) return;
    const QString next = username->text().trimmed();
    if (next.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("EChat"), QCoreApplication::translate("EChat", "Lo username non puo' essere vuoto."));
        return;
    }
    if (next == identity_.username) return;
    if (!conversations_.changeUsername(next)) {
        QMessageBox::warning(this, QStringLiteral("EChat"), QCoreApplication::translate("EChat", "Username non valido o non modificato."));
    }
}

void MainWindow::deleteMessageFromLink(const QString &messageId) {
    if (messageId.isEmpty()) return;
    const auto answer = QMessageBox::question(
        this, QCoreApplication::translate("EChat", "Elimina messaggio"),
        QCoreApplication::translate("EChat", "Eliminare questo messaggio per tutti i destinatari EChat?\n\nLa richiesta verra' cifrata e ritentata anche se un destinatario e' temporaneamente offline."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    if (!conversations_.deleteOwnMessage(messageId, selectedPolicy())) {
        QMessageBox::warning(this, QStringLiteral("EChat"),
                             QCoreApplication::translate("EChat", "Puoi eliminare solo i messaggi inviati da questo account."));
        return;
    }
    statusLabel_->setText(QCoreApplication::translate("EChat", "Messaggio eliminato; propagazione E2EE accodata"));
    refreshMessages();
}

} // namespace ec
