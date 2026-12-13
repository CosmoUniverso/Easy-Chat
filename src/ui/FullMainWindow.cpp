#include "ui/ConversationListView.h"
#include "ui/DeviceDiscovery.h"
#include "ui/ComposerSend.h"
#include "ui/ChatHistoryView.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include "ui/FullMainWindow.h"

#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "crypto/CryptoEngine.h"
#include "transport/TransportManager.h"
#include "transport/bluetooth/BluetoothTransport.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFileDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QMenu>
#include <QShortcut>
#include <QKeySequence>
#include <QSignalBlocker>
#include <QTimer>
#include <QPushButton>
#include <QScrollBar>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace ec {
namespace {

QString displayNameForPeer(const Peer &peer) {
    return peer.username.trimmed().isEmpty() ? peer.userId : peer.username;
}

QString initials(const QString &name) {
    const QString simplified = name.trimmed().simplified();
    if (simplified.isEmpty()) return QStringLiteral("?");
    const QStringList parts = simplified.split(' ', Qt::SkipEmptyParts);
    if (parts.size() >= 2)
        return (parts.first().left(1) + parts.last().left(1)).toUpper();
    return simplified.left(2).toUpper();
}

QString transportSummary(const RouteState &routes) {
    QStringList available;
    if (routes.bluetooth) available << QCoreApplication::translate("EChat", "Bluetooth");
    if (routes.lan) available << QCoreApplication::translate("EChat", "LAN");
    if (routes.internet) available << QCoreApplication::translate("EChat", "Internet");
    return available.isEmpty() ? QCoreApplication::translate("EChat", "offline") : available.join(QStringLiteral(" + "));
}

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

bool isPreviewableImage(const FileTransfer &transfer) {
    if (transfer.localPath.isEmpty()) return false;
    if (transfer.direction == FileTransferDirection::Incoming && transfer.state != QStringLiteral("received")) return false;
    if (!QFileInfo::exists(transfer.localPath)) return false;
    return transfer.mimeType.startsWith(QStringLiteral("image/"), Qt::CaseInsensitive);
}

QString transferDirectionSymbol(const FileTransfer &transfer) {
    return transfer.direction == FileTransferDirection::Outgoing ? QStringLiteral("↑") : QStringLiteral("↓");
}

QSize previewImageSize(const FileTransfer &transfer) {
    QImageReader reader(transfer.localPath);
    QSize size = reader.size();
    if (!size.isValid()) return QSize(300, 200);
    size.scale(QSize(320, 240), Qt::KeepAspectRatio);
    return size;
}

} // namespace

FullMainWindow::FullMainWindow(const LocalIdentity &identity, CryptoEngine &crypto, PeerManager &peers,
                               ConversationManager &conversations, TransportManager &transports,
                               BluetoothTransport &bluetooth, QWidget *parent)
    : QMainWindow(parent), identity_(identity), crypto_(crypto), peers_(peers), conversations_(conversations),
      transports_(transports), bluetooth_(bluetooth) {
    setWindowTitle(QCoreApplication::translate("EChat", "EChat Full — Easy Chat"));
    setAcceptDrops(true);
    resize(1480, 900);
    setMinimumSize(1120, 680);

    auto *central = new QWidget(this);
    central->setObjectName("fullRoot");
    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Left rail: quick actions and mode switch.
    auto *rail = new QWidget;
    rail->setObjectName("rail");
    rail->setFixedWidth(76);
    auto *railLayout = new QVBoxLayout(rail);
    railLayout->setContentsMargins(10, 14, 10, 14);
    railLayout->setSpacing(10);

    auto *logo = new QLabel(QStringLiteral("EC"));
    logo->setObjectName("railLogo");
    logo->setAlignment(Qt::AlignCenter);
    railLayout->addWidget(logo);

    auto makeRailButton = [rail](const QString &text, const QString &tip) {
        auto *button = new QPushButton(text, rail);
        button->setObjectName("railButton");
        button->setToolTip(tip);
        button->setFixedSize(52, 46);
        return button;
    };

    auto *newChatRail = makeRailButton(QStringLiteral("+C"), QCoreApplication::translate("EChat", "Nuova chat"));
    auto *newGroupRail = makeRailButton(QStringLiteral("+G"), QCoreApplication::translate("EChat", "Nuovo gruppo"));
    auto *bluetoothRail = makeRailButton(QStringLiteral("NET"), QCoreApplication::translate("EChat", "Dispositivi e connessioni"));
    auto *fileRail = makeRailButton(QStringLiteral("📎"), QCoreApplication::translate("EChat", "Allega file"));
    auto *lightRail = makeRailButton(QStringLiteral("L"), QCoreApplication::translate("EChat", "Passa a EChat Light"));
    railLayout->addWidget(newChatRail, 0, Qt::AlignHCenter);
    railLayout->addWidget(newGroupRail, 0, Qt::AlignHCenter);
    railLayout->addWidget(fileRail, 0, Qt::AlignHCenter);
    railLayout->addWidget(bluetoothRail, 0, Qt::AlignHCenter);
    railLayout->addStretch();
    railLayout->addWidget(lightRail, 0, Qt::AlignHCenter);

    // Conversation column.
    auto *sidebar = new QWidget;
    sidebar->setObjectName("fullSidebar");
    sidebar->setMinimumWidth(300);
    sidebar->setMaximumWidth(360);
    auto *side = new QVBoxLayout(sidebar);
    side->setContentsMargins(16, 16, 16, 14);
    side->setSpacing(10);

    auto *profileRow = new QHBoxLayout;
    auto *profileAvatar = new QLabel(initials(identity_.username));
    profileAvatar->setObjectName("profileAvatar");
    profileAvatar->setAlignment(Qt::AlignCenter);
    profileAvatar->setFixedSize(42, 42);
    auto *profileText = new QVBoxLayout;
    auto *profileName = new QLabel(QCoreApplication::translate("EChat", "EChat Full"));
    profileName->setObjectName("sidebarTitle");
    userLabel_ = new QLabel(QStringLiteral("@%1").arg(identity_.username));
    userLabel_->setObjectName("mutedLabel");
    profileText->addWidget(profileName);
    profileText->addWidget(userLabel_);
    auto *accountButton = new QPushButton(QCoreApplication::translate("EChat", "Account"));
    accountButton->setObjectName("ghostButton");
    profileRow->addWidget(profileAvatar);
    profileRow->addLayout(profileText, 1);
    profileRow->addWidget(accountButton);
    side->addLayout(profileRow);

    searchEdit_ = new QLineEdit;
    searchEdit_->setPlaceholderText(QCoreApplication::translate("EChat", "Cerca chat, gruppi o persone"));
    searchEdit_->setObjectName("fullSearch");
    side->addWidget(searchEdit_);

    auto *filters = new QHBoxLayout;
    filters->setSpacing(6);
    allFilterButton_ = new QPushButton(QCoreApplication::translate("EChat", "Tutte"));
    directFilterButton_ = new QPushButton(QCoreApplication::translate("EChat", "Chat"));
    groupFilterButton_ = new QPushButton(QCoreApplication::translate("EChat", "Gruppi"));
    for (auto *button : {allFilterButton_, directFilterButton_, groupFilterButton_}) {
        button->setCheckable(true);
        button->setObjectName("filterButton");
        filters->addWidget(button);
    }
    allFilterButton_->setChecked(true);
    side->addLayout(filters);

    conversationList_ = new QListWidget;
    conversationList_->setObjectName("fullConversationList");
    conversationList_->setSpacing(4);
    conversationList_->setContextMenuPolicy(Qt::CustomContextMenu);
    conversationList_->setAcceptDrops(false);
    side->addWidget(conversationList_, 1);

    auto *newRow = new QHBoxLayout;
    auto *newChatButton = new QPushButton(QCoreApplication::translate("EChat", "+ Chat"));
    auto *newGroupButton = new QPushButton(QCoreApplication::translate("EChat", "+ Gruppo"));
    newChatButton->setObjectName("secondaryButton");
    newGroupButton->setObjectName("secondaryButton");
    newRow->addWidget(newChatButton);
    newRow->addWidget(newGroupButton);
    side->addLayout(newRow);

    // Main chat column.
    auto *chat = new QWidget;
    chat->setObjectName("fullChat");
    auto *chatLayout = new QVBoxLayout(chat);
    chatLayout->setContentsMargins(0, 0, 0, 0);
    chatLayout->setSpacing(0);

    auto *header = new QWidget;
    header->setObjectName("fullHeader");
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(22, 14, 20, 14);
    headerLayout->setSpacing(12);

    auto *avatar = new QLabel(QStringLiteral("—"));
    avatar->setObjectName("chatAvatar");
    avatar->setAlignment(Qt::AlignCenter);
    avatar->setFixedSize(46, 46);
    auto *headerText = new QVBoxLayout;
    headerText->setSpacing(2);
    conversationTitle_ = new QLabel(QCoreApplication::translate("EChat", "Seleziona una conversazione"));
    conversationTitle_->setObjectName("fullConversationTitle");
    conversationSubtitle_ = new QLabel(QCoreApplication::translate("EChat", "EChat Full · stessa rete, crittografia e cronologia della modalità Light"));
    conversationSubtitle_->setObjectName("mutedLabel");
    headerText->addWidget(conversationTitle_);
    headerText->addWidget(conversationSubtitle_);
    manageGroupButton_ = new QPushButton(QCoreApplication::translate("EChat", "Gestisci gruppo"));
    manageGroupButton_->setObjectName("ghostButton");
    manageGroupButton_->setVisible(false);
    auto *lightButton = new QPushButton(QCoreApplication::translate("EChat", "Light"));
    lightButton->setObjectName("ghostButton");
    headerLayout->addWidget(avatar);
    headerLayout->addLayout(headerText, 1);
    headerLayout->addWidget(manageGroupButton_);
    headerLayout->addWidget(lightButton);
    chatLayout->addWidget(header);

    messages_ = new ChatHistoryView;
    messages_->setObjectName("fullMessages");
    messages_->setOpenLinks(false);
    messages_->setOpenExternalLinks(false);
    messages_->setAcceptDrops(false);
    chatLayout->addWidget(messages_, 1);

    auto *composerWrap = new QWidget;
    composerWrap->setObjectName("fullComposerWrap");
    auto *composerColumn = new QVBoxLayout(composerWrap);
    composerColumn->setContentsMargins(20, 10, 20, 16);
    composerColumn->setSpacing(8);

    replyBar_ = new QWidget;
    replyBar_->setObjectName(QStringLiteral("replyBar"));
    auto *replyLayout = new QHBoxLayout(replyBar_);
    replyLayout->setContentsMargins(10, 7, 8, 7);
    replyLayout->setSpacing(8);
    replyLabel_ = new QLabel;
    replyLabel_->setObjectName(QStringLiteral("replyLabel"));
    replyLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *cancelReplyButton = new QPushButton(QStringLiteral("×"));
    cancelReplyButton->setObjectName(QStringLiteral("replyCancel"));
    cancelReplyButton->setToolTip(QCoreApplication::translate("EChat", "Annulla risposta"));
    cancelReplyButton->setFixedSize(28, 26);
    replyLayout->addWidget(replyLabel_, 1);
    replyLayout->addWidget(cancelReplyButton);
    replyBar_->setVisible(false);
    composerColumn->addWidget(replyBar_);

    auto *composer = new QHBoxLayout;
    composer->setContentsMargins(0, 0, 0, 0);
    composer->setSpacing(10);
    messageEdit_ = new QLineEdit;
    messageEdit_->setObjectName("fullMessageEdit");
    messageEdit_->setPlaceholderText(QCoreApplication::translate("EChat", "Scrivi un messaggio… oppure trascina qui un file"));
    messageEdit_->setAcceptDrops(false);
    auto *attachButton = new QPushButton(QCoreApplication::translate("EChat", "📎 File"));
    attachButton->setObjectName("secondaryButton");
    auto *sendButton = new QPushButton(QCoreApplication::translate("EChat", "Invia"));
    sendButton->setObjectName("primaryButton");
    sendButton->setMinimumWidth(94);
    composer->addWidget(attachButton);
    composer->addWidget(messageEdit_, 1);
    composer->addWidget(sendButton);
    composerColumn->addLayout(composer);
    chatLayout->addWidget(composerWrap);

    statusLabel_ = new QLabel(QCoreApplication::translate("EChat", "Pronto"));
    statusLabel_->setObjectName("fullStatus");
    statusLabel_->setContentsMargins(20, 5, 20, 6);
    chatLayout->addWidget(statusLabel_);

    // Right details column.
    auto *details = new QWidget;
    details->setObjectName("detailsPanel");
    details->setMinimumWidth(270);
    details->setMaximumWidth(360);
    auto *detailsLayout = new QVBoxLayout(details);
    detailsLayout->setContentsMargins(18, 18, 18, 18);
    detailsLayout->setSpacing(10);

    detailsTitle_ = new QLabel(QCoreApplication::translate("EChat", "Dettagli"));
    detailsTitle_->setObjectName("detailsTitle");
    detailsLayout->addWidget(detailsTitle_);

    auto *networkCard = new QWidget;
    networkCard->setObjectName("infoCard");
    auto *networkLayout = new QVBoxLayout(networkCard);
    networkLayout->setContentsMargins(12, 12, 12, 12);
    networkLayout->setSpacing(6);
    auto *networkTitle = new QLabel(QCoreApplication::translate("EChat", "Connessione"));
    networkTitle->setObjectName("cardTitle");
    routeLabel_ = new QLabel(QCoreApplication::translate("EChat", "Nessuna route"));
    routeLabel_->setObjectName("cardBody");
    routeLabel_->setWordWrap(true);
    queueLabel_ = new QLabel(conversations_.reliabilitySummary());
    queueLabel_->setObjectName("mutedLabel");
    policyBox_ = new QComboBox;
    policyBox_->addItem(QCoreApplication::translate("EChat", "Auto"), static_cast<int>(TransportPolicy::Auto));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo Bluetooth"), static_cast<int>(TransportPolicy::BluetoothOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo LAN"), static_cast<int>(TransportPolicy::LanOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Solo Internet"), static_cast<int>(TransportPolicy::InternetOnly));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci Bluetooth"), static_cast<int>(TransportPolicy::PreferBluetooth));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci LAN"), static_cast<int>(TransportPolicy::PreferLan));
    policyBox_->addItem(QCoreApplication::translate("EChat", "Preferisci Internet"), static_cast<int>(TransportPolicy::PreferInternet));
    networkLayout->addWidget(networkTitle);
    networkLayout->addWidget(routeLabel_);
    networkLayout->addWidget(queueLabel_);
    networkLayout->addWidget(policyBox_);
    detailsLayout->addWidget(networkCard);

    auto *securityCard = new QWidget;
    securityCard->setObjectName("infoCard");
    auto *securityLayout = new QVBoxLayout(securityCard);
    securityLayout->setContentsMargins(12, 12, 12, 12);
    securityLayout->setSpacing(5);
    auto *securityTitle = new QLabel(QCoreApplication::translate("EChat", "Sicurezza"));
    securityTitle->setObjectName("cardTitle");
    securityLabel_ = new QLabel(QCoreApplication::translate("EChat", "E2EE v2"));
    securityLabel_->setObjectName("cardBody");
    securityLabel_->setWordWrap(true);
    securityLayout->addWidget(securityTitle);
    securityLayout->addWidget(securityLabel_);
    detailsLayout->addWidget(securityCard);

    auto *transfersCard = new QWidget;
    transfersCard->setObjectName("infoCard");
    auto *transfersLayout = new QVBoxLayout(transfersCard);
    transfersLayout->setContentsMargins(12, 12, 12, 12);
    transfersLayout->setSpacing(6);
    auto *transfersTitle = new QLabel(QCoreApplication::translate("EChat", "Trasferimenti"));
    transfersTitle->setObjectName("cardTitle");
    transfersList_ = new QListWidget;
    transfersList_->setObjectName("transfersList");
    transfersList_->setMaximumHeight(190);
    transfersList_->setSelectionMode(QAbstractItemView::SingleSelection);
    transfersList_->setAcceptDrops(false);
    transfersLayout->addWidget(transfersTitle);
    transfersLayout->addWidget(transfersList_);
    detailsLayout->addWidget(transfersCard);

    auto *membersCard = new QWidget;
    membersCard->setObjectName("infoCard");
    auto *membersLayout = new QVBoxLayout(membersCard);
    membersLayout->setContentsMargins(12, 12, 12, 12);
    membersLayout->setSpacing(6);
    auto *membersTitle = new QLabel(QCoreApplication::translate("EChat", "Persone"));
    membersTitle->setObjectName("cardTitle");
    membersList_ = new QListWidget;
    membersList_->setObjectName("membersList");
    membersList_->setSelectionMode(QAbstractItemView::NoSelection);
    membersList_->setAcceptDrops(false);
    membersLayout->addWidget(membersTitle);
    membersLayout->addWidget(membersList_);
    detailsLayout->addWidget(membersCard, 1);

    auto *bluetoothButton = new QPushButton(QCoreApplication::translate("EChat", "Dispositivi e connessioni"));
    bluetoothButton->setObjectName("secondaryButton");
    detailsLayout->addWidget(bluetoothButton);

    root->addWidget(rail);
    root->addWidget(sidebar);
    root->addWidget(chat, 1);
    root->addWidget(details);
    setCentralWidget(central);
    applyTheme();

    auto switchToLight = [this] { emit requestLightMode(currentConversationId_); };
    connect(lightRail, &QPushButton::clicked, this, switchToLight);
    connect(lightButton, &QPushButton::clicked, this, switchToLight);
    connect(newChatRail, &QPushButton::clicked, this, &FullMainWindow::createDirectChat);
    connect(newGroupRail, &QPushButton::clicked, this, &FullMainWindow::createGroup);
    connect(bluetoothRail, &QPushButton::clicked, this, &FullMainWindow::openBluetoothScanner);
    connect(fileRail, &QPushButton::clicked, this, &FullMainWindow::sendFileFromDialog);
    connect(bluetoothButton, &QPushButton::clicked, this, &FullMainWindow::openBluetoothScanner);
    connect(transfersList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (!item) return;
        const QString transferId = item->data(Qt::UserRole).toString();
        if (!transferId.isEmpty()) openFileFromLink(transferId);
    });
    connect(attachButton, &QPushButton::clicked, this, &FullMainWindow::sendFileFromDialog);
    connect(newChatButton, &QPushButton::clicked, this, &FullMainWindow::createDirectChat);
    connect(newGroupButton, &QPushButton::clicked, this, &FullMainWindow::createGroup);
    connect(accountButton, &QPushButton::clicked, this, &FullMainWindow::openAccountSettings);
    connect(manageGroupButton_, &QPushButton::clicked, this, &FullMainWindow::manageCurrentGroup);
    connect(cancelReplyButton, &QPushButton::clicked, this, &FullMainWindow::cancelReply);

    connect(allFilterButton_, &QPushButton::clicked, this, [this] { setConversationFilter(0); });
    connect(directFilterButton_, &QPushButton::clicked, this, [this] { setConversationFilter(1); });
    connect(groupFilterButton_, &QPushButton::clicked, this, [this] { setConversationFilter(2); });
    connect(searchEdit_, &QLineEdit::textChanged, this, [this] { refreshConversations(); });
    connect(conversationList_, &QListWidget::customContextMenuRequested, this, &FullMainWindow::openConversationContextMenu);

    auto *searchShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(searchShortcut, &QShortcut::activated, this, [this] { searchEdit_->setFocus(); searchEdit_->selectAll(); });
    auto *chatShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+N")), this);
    connect(chatShortcut, &QShortcut::activated, this, &FullMainWindow::createDirectChat);
    auto *groupShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")), this);
    connect(groupShortcut, &QShortcut::activated, this, &FullMainWindow::createGroup);
    auto *lightShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")), this);
    connect(lightShortcut, &QShortcut::activated, this, switchToLight);
    auto *fileShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")), this);
    connect(fileShortcut, &QShortcut::activated, this, &FullMainWindow::sendFileFromDialog);

    connect(conversationList_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current) {
        if (!current) return;
        const QString id = current->data(Qt::UserRole).toString();
        QTimer::singleShot(0, this, [this, id] {
            const auto *selected = conversationList_->currentItem();
            if (selected && selected->data(Qt::UserRole).toString() == id) selectConversation(id);
        });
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

    connect(policyBox_, &QComboBox::currentIndexChanged, this, [this] {
        refreshRouteStatus();
        if (!currentConversationId_.isEmpty())
            conversations_.retryQueuedMessages(currentConversationId_, selectedPolicy());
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

    connect(&conversations_, &ConversationManager::conversationUpdated, this, [this](const Conversation &conversation) {
        Q_UNUSED(conversation);
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::messageAdded, this, [this](const Message &message) {
        Q_UNUSED(message);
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
        refreshDetails();
    });
    connect(&conversations_, &ConversationManager::deliveryInfo, this, [this](const QString &, const QString &info) {
        statusLabel_->setText(info);
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::reliabilityStateChanged, this, [this] {
        scheduleNetworkRefresh();
    });
    connect(&conversations_, &ConversationManager::protocolError, this, [this](const QString &error) {
        statusLabel_->setText(error);
    });
    connect(&peers_, &PeerManager::peerUpdated, this, [this](const Peer &) {
        scheduleNetworkRefresh();
    });
    connect(&peers_, &PeerManager::securityWarning, this, [this](const QString &warning) {
        statusLabel_->setText(warning);
        QMessageBox::warning(this, QCoreApplication::translate("EChat", "EChat — sicurezza"), warning);
    });
    connect(&transports_, &TransportManager::statusMessage, statusLabel_, &QLabel::setText);
    connect(&bluetooth_, &BluetoothTransport::connectionChanged, this, [this](const QString &, bool) {
        refreshRouteStatus();
    });

    refreshConversations();
    refreshDetails();
    refreshTransfers();
}

void FullMainWindow::applyTheme() {
    setStyleSheet(R"(
        #fullRoot, #fullChat { background:#0f1115; color:#edf0f5; }
        #rail { background:#0b0d11; border-right:1px solid #242833; }
        #fullSidebar { background:#171a21; border-right:1px solid #292e38; }
        #detailsPanel { background:#151820; border-left:1px solid #292e38; }
        #fullHeader { background:#13161c; border-bottom:1px solid #292e38; }
        #fullComposerWrap { background:#13161c; border-top:1px solid #292e38; }
        #replyBar { background:#202631; border:1px solid #343c49; border-left:3px solid #6d78ff; border-radius:8px; }
        #replyLabel { color:#cbd3df; font-size:11px; }
        #replyCancel { background:transparent; color:#aeb7c5; border:none; border-radius:6px; padding:0; font-size:17px; }
        #replyCancel:hover { background:#303743; color:#ffffff; }
        #fullStatus { background:#0d0f13; color:#8993a3; font-size:11px; }

        #railLogo { background:#5865f2; color:#ffffff; border-radius:16px; font-weight:900; font-size:16px; padding:8px; }
        #railButton { background:#20242c; color:#dfe4ec; border:none; border-radius:14px; font-weight:800; }
        #railButton:hover { background:#5865f2; color:#ffffff; }
        #profileAvatar, #chatAvatar { background:#2a3040; color:#ffffff; border-radius:16px; font-weight:800; }
        #sidebarTitle { font-size:17px; font-weight:800; color:#ffffff; }
        #fullConversationTitle { font-size:19px; font-weight:800; color:#ffffff; }
        #detailsTitle { font-size:18px; font-weight:800; color:#f5f7fa; }
        #cardTitle { color:#f0f3f7; font-size:12px; font-weight:800; }
        #cardBody { color:#c4cbd6; font-size:12px; }
        #mutedLabel { color:#8f99a8; font-size:11px; }

        #fullSearch, #fullMessageEdit, QComboBox {
            background:#222630; color:#eef2f7; border:1px solid #323844;
            border-radius:10px; padding:10px 12px; selection-background-color:#5865f2;
        }
        #fullMessageEdit { font-size:14px; padding:12px 14px; }

        #fullConversationList, #membersList, #transfersList { background:transparent; color:#e4e8ee; border:none; outline:none; }
        #fullConversationList::item { padding:12px 10px; border-radius:10px; }
        #fullConversationList::item:hover { background:#222731; }
        #fullConversationList::item:selected { background:#30384a; color:#ffffff; }
        #membersList::item { padding:7px 4px; border-radius:7px; }
        #membersList::item:hover { background:#20242d; }
        #transfersList::item { padding:7px 5px; border-radius:7px; }
        #transfersList::item:hover { background:#20242d; }
        #transfersList::item:selected { background:#2c3445; color:#ffffff; }

        #fullMessages { background:#0f1115; color:#edf0f5; border:none; padding:18px; }
        #infoCard { background:#1c2028; border:1px solid #2c323e; border-radius:12px; }

        QPushButton { border:none; border-radius:9px; padding:9px 12px; font-weight:700; }
        #primaryButton { background:#5865f2; color:#ffffff; }
        #primaryButton:hover { background:#6874f5; }
        #secondaryButton { background:#252a34; color:#e7ebf1; }
        #secondaryButton:hover { background:#303641; }
        #ghostButton { background:transparent; color:#b7c0cd; border:1px solid #303641; padding:7px 10px; }
        #ghostButton:hover { background:#242933; color:#ffffff; }
        #filterButton { background:#20242c; color:#aeb7c5; padding:7px 10px; }
        #filterButton:hover { background:#282e39; color:#ffffff; }
        #filterButton:checked { background:#5865f2; color:#ffffff; }
    )");
}

TransportPolicy FullMainWindow::selectedPolicy() const {
    return static_cast<TransportPolicy>(policyBox_->currentData().toInt());
}

void FullMainWindow::setConversationFilter(int mode) {
    conversationFilter_ = mode;
    allFilterButton_->setChecked(mode == 0);
    directFilterButton_->setChecked(mode == 1);
    groupFilterButton_->setChecked(mode == 2);
    refreshConversations();
}

void FullMainWindow::scheduleNetworkRefresh() {
    if (networkRefreshPending_) return;
    networkRefreshPending_ = true;
    QTimer::singleShot(35, this, [this] {
        networkRefreshPending_ = false;
        refreshConversations();
        refreshHeader();
        refreshMessages();
        refreshTransfers(); refreshDetails();
        refreshRouteStatus();
    });
}

void FullMainWindow::refreshConversations() {
    if (!conversationList_) return;
    const QString selected = currentConversationId_;
    const QString filter = searchEdit_ ? searchEdit_->text().trimmed() : QString();
    QList<ConversationRow> rows;

    auto list = conversations_.conversations();
    std::sort(list.begin(), list.end(), [this](const Conversation &a, const Conversation &b) {
        const bool pinnedA = conversations_.conversationPinned(a.id);
        const bool pinnedB = conversations_.conversationPinned(b.id);
        if (pinnedA != pinnedB) return pinnedA > pinnedB;
        const qint64 activityA = conversations_.lastActivityMs(a.id);
        const qint64 activityB = conversations_.lastActivityMs(b.id);
        if (activityA != activityB) return activityA > activityB;
        return a.name.toLower() < b.name.toLower();
    });

    for (const auto &conversation : list) {
        if (conversationFilter_ == 1 && conversation.type != ConversationType::Direct) continue;
        if (conversationFilter_ == 2 && conversation.type != ConversationType::Group) continue;
        QString title = conversation.name.isEmpty() ? conversation.id.left(8) : conversation.name;
        const Message latest = conversations_.latestMessage(conversation.id);
        const QString draft = conversations_.conversationDraft(conversation.id).trimmed();
        const int unread = conversations_.unreadCount(conversation.id);
        const bool pinned = conversations_.conversationPinned(conversation.id);

        QString searchHaystack = title;
        const QString latestPreview = messagePreview(latest);
        if (!latestPreview.isEmpty()) searchHaystack += QStringLiteral(" ") + latestPreview;
        if (!filter.isEmpty() && !searchHaystack.contains(filter, Qt::CaseInsensitive)) continue;

        QString preview;
        if (!draft.isEmpty()) {
            QString compact = draft.simplified();
            if (compact.size() > 46) compact = compact.left(43) + QStringLiteral("...");
            preview = QCoreApplication::translate("EChat", "Bozza: %1").arg(compact);
        } else if (!latest.id.isEmpty()) {
            QString compact = messagePreview(latest);
            if (compact.size() > 46) compact = compact.left(43) + QStringLiteral("...");
            QString sender;
            if (latest.senderId == identity_.userId) sender = QStringLiteral("Tu: ");
            else if (conversation.type == ConversationType::Group && peers_.hasPeer(latest.senderId))
                sender = displayNameForPeer(peers_.peer(latest.senderId)) + QStringLiteral(": ");
            preview = sender + compact;
        } else {
            preview = conversation.type == ConversationType::Group
                          ? QCoreApplication::translate("EChat", "Gruppo · %1 membri").arg(conversation.memberIds.size())
                          : QCoreApplication::translate("EChat", "Chat diretta");
        }

        QString timeText;
        const qint64 activity = conversations_.lastActivityMs(conversation.id);
        if (activity > 0) {
            const QDateTime when = QDateTime::fromMSecsSinceEpoch(activity).toLocalTime();
            const QDate today = QDate::currentDate();
            timeText = when.date() == today ? when.toString(QStringLiteral("HH:mm"))
                                            : when.toString(QStringLiteral("dd/MM"));
        }

        const QString kindPrefix = conversation.type == ConversationType::Group ? QStringLiteral("# ") : QStringLiteral("● ");
        const QString pinPrefix = pinned ? QStringLiteral("★ ") : QString();
        const QString unreadSuffix = unread > 0 ? QStringLiteral("  [%1]").arg(unread) : QString();
        const QString timeSuffix = timeText.isEmpty() ? QString() : QStringLiteral("   %1").arg(timeText);
        const QString rowText = QStringLiteral("%1%2%3%4\n   %5%6")
            .arg(pinPrefix, kindPrefix, title, unreadSuffix, preview, timeSuffix);
        QString routeTip;
        if (conversation.type == ConversationType::Direct) {
            for (const auto &id : conversation.memberIds) {
                if (id == identity_.userId || !peers_.hasPeer(id)) continue;
                routeTip = transportSummary(transports_.routesFor(peers_.peer(id)));
                break;
            }
        }
        rows.append({conversation.id, rowText, QStringLiteral("%1%2").arg(conversation.id,
                         routeTip.isEmpty() ? QString() : QStringLiteral("\nRoute: %1").arg(routeTip)), unread});
    }
    reconcileConversationRows(conversationList_, rows, selected);
}

void FullMainWindow::openConversationContextMenu(const QPoint &pos) {
    auto *item = conversationList_ ? conversationList_->itemAt(pos) : nullptr;
    if (!item) return;
    const QString id = item->data(Qt::UserRole).toString();
    if (id.isEmpty()) return;

    QMenu menu(this);
    const bool pinned = conversations_.conversationPinned(id);
    QAction *pinAction = menu.addAction(pinned ? QCoreApplication::translate("EChat", "Rimuovi dai fissati") : QCoreApplication::translate("EChat", "Fissa in alto"));
    const int unread = conversations_.unreadCount(id);
    QAction *readAction = menu.addAction(unread > 0 ? QCoreApplication::translate("EChat", "Segna come letto") : QCoreApplication::translate("EChat", "Segna come non letto"));
    menu.addSeparator();
    QAction *openAction = menu.addAction(QCoreApplication::translate("EChat", "Apri conversazione"));
    QAction *chosen = menu.exec(conversationList_->viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == pinAction) conversations_.setConversationPinned(id, !pinned);
    else if (chosen == readAction) {
        if (unread > 0) conversations_.markConversationRead(id);
        else conversations_.markConversationUnread(id);
    } else if (chosen == openAction) selectConversation(id);
}

void FullMainWindow::loadDraftForCurrentConversation() {
    if (!messageEdit_) return;
    const QSignalBlocker blocker(messageEdit_);
    messageEdit_->setText(currentConversationId_.isEmpty() ? QString{} : conversations_.conversationDraft(currentConversationId_));
}

void FullMainWindow::confirmVisibleConversation(bool receiptsEnabled) {
    if (QGuiApplication::applicationState() != Qt::ApplicationActive || currentConversationId_.isEmpty() || networkRefreshPending_) return;
    if (isVisible() && !isMinimized() && isActiveWindow() && messages_->readyAtBottom(currentConversationId_))
        conversations_.markConversationViewed(currentConversationId_, selectedPolicy(), receiptsEnabled);
}

void FullMainWindow::activateConversation(const QString &id) {
    if (id.isEmpty()) return;
    selectConversation(id);
}

void FullMainWindow::selectConversation(const QString &id) {
    if (id != currentConversationId_) cancelReply();
    currentConversationId_ = id;
    loadDraftForCurrentConversation();
    refreshHeader();
    refreshMessages();
    refreshDetails();
    refreshTransfers();
    refreshRouteStatus();
    if (messageEdit_) messageEdit_->setFocus();
}

void FullMainWindow::refreshHeader() {
    if (currentConversationId_.isEmpty()) {
        conversationTitle_->setText(QCoreApplication::translate("EChat", "Seleziona una conversazione"));
        conversationSubtitle_->setText(QCoreApplication::translate("EChat", "Le modalità Light e Full condividono account, messaggi e rete"));
        manageGroupButton_->setVisible(false);
        return;
    }

    const Conversation conversation = conversations_.conversation(currentConversationId_);
    conversationTitle_->setText(conversation.type == ConversationType::Group
                                    ? QStringLiteral("# %1").arg(conversation.name)
                                    : conversation.name);
    manageGroupButton_->setVisible(conversation.type == ConversationType::Group);

    if (conversation.type == ConversationType::Group) {
        conversationSubtitle_->setText(QCoreApplication::translate("EChat", "%1 membri · E2EE fan-out · mesh P2P")
                                           .arg(conversation.memberIds.size()));
        return;
    }

    for (const auto &id : conversation.memberIds) {
        if (id == identity_.userId || !peers_.hasPeer(id)) continue;
        const Peer peer = peers_.peer(id);
        const RouteState routes = transports_.routesFor(peer);
        conversationSubtitle_->setText(QStringLiteral("%1 · %2")
                                           .arg(transportSummary(routes))
                                           .arg(peer.identityFingerprint.isEmpty()
                                                    ? QCoreApplication::translate("EChat", "fingerprint non disponibile")
                                                    : peer.identityFingerprint));
        return;
    }
    conversationSubtitle_->setText(QCoreApplication::translate("EChat", "Peer non ancora disponibile"));
}

void FullMainWindow::refreshMessages() {
    if (currentConversationId_.isEmpty()) {
        messages_->setHistory(QString{}, QCoreApplication::translate("EChat", "<html><body style='font-family:sans-serif;background:#0f1115;color:#8f99a8;'><div style='text-align:center;margin-top:150px;font-size:15px;'>Scegli una chat dalla colonna a sinistra.</div></body></html>"));
        return;
    }

    QString html = QStringLiteral("<html><body style='font-family:sans-serif;background:#0f1115;color:#edf0f5;'>");
    const auto items = conversations_.messages(currentConversationId_);
    QString lastDay;
    for (const auto &message : items) {
        const bool mine = message.senderId == identity_.userId;
        QString sender = mine ? QCoreApplication::translate("EChat", "Tu") : message.senderId;
        if (peers_.hasPeer(message.senderId)) sender = displayNameForPeer(peers_.peer(message.senderId));

        const QDateTime when = QDateTime::fromMSecsSinceEpoch(message.timestampMs).toLocalTime();
        const QString day = when.date().toString(QStringLiteral("dd/MM/yyyy"));
        if (day != lastDay) {
            html += QStringLiteral("<div style='text-align:center;margin:15px 0 10px;color:#7f8998;font-size:10px;'>%1</div>")
                        .arg(day.toHtmlEscaped());
            lastDay = day;
        }

        const QString time = when.toString(QStringLiteral("HH:mm"));
        const QString delivery = mine ? conversations_.deliveryIndicator(message.id) : QString();
        QString meta = delivery.isEmpty() ? time : QStringLiteral("%1 · %2").arg(time).arg(delivery);
        const bool read = mine && conversations_.allRecipientsRead(message.id);
        if (message.editedAtMs > 0) meta += QCoreApplication::translate("EChat", " · modificato");
        QString metaHtml = meta.toHtmlEscaped();
        if (read) metaHtml.replace(delivery.toHtmlEscaped(), QStringLiteral("<span style='color:#63d8ff;'>%1</span>").arg(delivery.toHtmlEscaped()));
        const QString align = mine ? QStringLiteral("right") : QStringLiteral("left");
        const QString background = mine ? QStringLiteral("#384997") : QStringLiteral("#20242c");
        const QString border = mine ? QStringLiteral("#4d5fb6") : QStringLiteral("#2f3540");

        QString actions = QCoreApplication::translate("EChat", " · <a href=\"echat-reply:%1\" style=\"color:#dce1ff;text-decoration:none;\">Rispondi</a>")
                              .arg(message.id.toHtmlEscaped());
        if (mine) {
            if (message.kind == QStringLiteral("text"))
                actions += QCoreApplication::translate("EChat", " · <a href=\"echat-edit:%1\" style=\"color:#dce1ff;text-decoration:none;\">Modifica</a>")
                               .arg(message.id.toHtmlEscaped());
            actions += QCoreApplication::translate("EChat", " · <a href=\"echat-delete:%1\" style=\"color:#dce1ff;text-decoration:none;\">Elimina</a>")
                           .arg(message.id.toHtmlEscaped());
        }

        QString replyBlock;
        if (!message.replyToMessageId.isEmpty()) {
            const Message quoted = conversations_.message(message.replyToMessageId);
            if (!quoted.id.isEmpty() && quoted.conversationId == currentConversationId_) {
                QString quotedSender = quoted.senderId == identity_.userId ? QCoreApplication::translate("EChat", "Tu") : quoted.senderId;
                if (peers_.hasPeer(quoted.senderId)) quotedSender = displayNameForPeer(peers_.peer(quoted.senderId));
                QString quotedText = messagePreview(quoted);
                if (quotedText.size() > 140) quotedText = quotedText.left(137) + QStringLiteral("...");
                replyBlock = QStringLiteral(
                    "<div style='background:#171b22;border-left:3px solid #7b84ff;border-radius:7px;padding:6px 8px;margin-bottom:7px;'>"
                    "<a href=\"echat-jump:%1\" style=\"text-decoration:none;color:#cbd2ff;\"><b>%2</b><br>"
                    "<span style='color:#aab3c0;'>%3</span></a></div>")
                    .arg(quoted.id.toHtmlEscaped(), quotedSender.toHtmlEscaped(), quotedText.toHtmlEscaped());
            } else {
                replyBlock = QStringLiteral(
                    "<div style='background:#171b22;border-left:3px solid #596273;border-radius:7px;padding:6px 8px;margin-bottom:7px;color:#8f99a8;'>"
                    "Messaggio originale non disponibile</div>");
            }
        }

        QString body;
        if (message.kind == QStringLiteral("file")) {
            const FileTransfer transfer = conversations_.fileTransfer(message.fileTransferId);
            const QString transferStatus = conversations_.fileTransferStatus(message.fileTransferId);
            const bool canOpen = !transfer.id.isEmpty() && !transfer.localPath.isEmpty() &&
                                 (transfer.direction == FileTransferDirection::Outgoing || transfer.state == QStringLiteral("received"));
            const QString openAction = canOpen
                ? QCoreApplication::translate("EChat", " · <a href=\"echat-openfile:%1\" style=\"color:#dce1ff;text-decoration:none;\">Apri</a>").arg(message.fileTransferId.toHtmlEscaped())
                : QString();
            QString imagePreview;
            if (isPreviewableImage(transfer)) {
                const QString imageUrl = QUrl::fromLocalFile(transfer.localPath).toString(QUrl::FullyEncoded).toHtmlEscaped();
                const QSize previewSize = previewImageSize(transfer);
                imagePreview = QStringLiteral(
                    "<div style='margin:7px 0 4px;'><a href=\"echat-openfile:%1\">"
                    "<img src=\"%2\" width=\"%3\" height=\"%4\"></a></div>")
                    .arg(message.fileTransferId.toHtmlEscaped(), imageUrl)
                    .arg(previewSize.width())
                    .arg(previewSize.height());
            }
            body = QStringLiteral("<div style='min-width:260px;'><b>📎 %1</b>%5<br>"
                                  "<span style='color:#aeb7c5;font-size:12px;'>%2 · %3%4</span></div>")
                       .arg(message.fileName.toHtmlEscaped(), humanBytes(message.fileSize), transferStatus.toHtmlEscaped(), openAction, imagePreview);
        } else {
            body = message.text.toHtmlEscaped();
            body.replace(QStringLiteral("\n"), QStringLiteral("<br>"));
        }
        html += QStringLiteral(
                    "<a name=\"%8\"></a><div style='text-align:%1;margin:8px 7px;'>"
                    "<div style='display:inline-block;max-width:70%;background:%2;border:1px solid %3;"
                    "border-radius:14px;padding:9px 12px;text-align:left;'>"
                    "<div style='font-size:10px;color:#b2bbc9;margin-bottom:4px;'><b>%4</b> · %5%6</div>"
                    "%7<div style='font-size:14px;line-height:1.35;'>%9</div>"
                    "</div></div>")
                    .arg(align, background, border, sender.toHtmlEscaped(), metaHtml, actions,
                         replyBlock, message.id.toHtmlEscaped(), body);
    }
    if (items.isEmpty()) {
        html += QCoreApplication::translate("EChat", "<div style='text-align:center;margin-top:120px;color:#7f8998;'>Nessun messaggio. Scrivi il primo messaggio.</div>");
    }
    html += QStringLiteral("</body></html>");
    messages_->setHistory(currentConversationId_, html);
}

void FullMainWindow::refreshDetails() {
    membersList_->clear();
    if (currentConversationId_.isEmpty()) {
        detailsTitle_->setText(QCoreApplication::translate("EChat", "Dettagli"));
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · Ed25519 + X25519 + XChaCha20-Poly1305"));
        auto *item = new QListWidgetItem(QCoreApplication::translate("EChat", "Seleziona una conversazione"), membersList_);
        item->setFlags(Qt::NoItemFlags);
        return;
    }

    const Conversation conversation = conversations_.conversation(currentConversationId_);
    detailsTitle_->setText(conversation.type == ConversationType::Group ? QCoreApplication::translate("EChat", "Dettagli gruppo")
                                                                        : QCoreApplication::translate("EChat", "Dettagli chat"));

    if (conversation.type == ConversationType::Group) {
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · fan-out cifrato per destinatario · relay firmato"));
    } else {
        securityLabel_->setText(QCoreApplication::translate("EChat", "E2EE v2 · Ed25519 + X25519 + XChaCha20-Poly1305"));
    }

    for (const auto &id : conversation.memberIds) {
        QString label;
        QString toolTip = id;
        if (id == identity_.userId) {
            label = QCoreApplication::translate("EChat", "Tu · @%1").arg(identity_.username);
        } else if (peers_.hasPeer(id)) {
            const Peer peer = peers_.peer(id);
            const QString route = transportSummary(transports_.routesFor(peer));
            label = QStringLiteral("%1 · %2").arg(displayNameForPeer(peer)).arg(route);
            toolTip = peer.identityFingerprint.isEmpty() ? id : peer.identityFingerprint;
        } else {
            label = QCoreApplication::translate("EChat", "%1 · sconosciuto").arg(id.left(12));
        }
        auto *item = new QListWidgetItem(label, membersList_);
        item->setToolTip(toolTip);
    }
}

void FullMainWindow::refreshTransfers() {
    if (!transfersList_) return;
    transfersList_->clear();
    if (currentConversationId_.isEmpty()) {
        auto *item = new QListWidgetItem(QCoreApplication::translate("EChat", "Nessun trasferimento"), transfersList_);
        item->setFlags(Qt::NoItemFlags);
        return;
    }

    const auto transfers = conversations_.fileTransfers(currentConversationId_, 12);
    if (transfers.isEmpty()) {
        auto *item = new QListWidgetItem(QCoreApplication::translate("EChat", "Nessun file in questa chat"), transfersList_);
        item->setFlags(Qt::NoItemFlags);
        return;
    }

    for (const auto &transfer : transfers) {
        const QString status = conversations_.fileTransferStatus(transfer.id);
        const QString label = QStringLiteral("%1  %2\n%3 · %4")
                                  .arg(transferDirectionSymbol(transfer), transfer.fileName, humanBytes(transfer.fileSize), status);
        auto *item = new QListWidgetItem(label, transfersList_);
        item->setData(Qt::UserRole, transfer.id);
        item->setToolTip(transfer.localPath.isEmpty()
                             ? QCoreApplication::translate("EChat", "Doppio click disponibile quando il file è locale/completo")
                             : transfer.localPath);
    }
}

void FullMainWindow::refreshRouteStatus() {
    queueLabel_->setText(conversations_.reliabilitySummary());
    if (currentConversationId_.isEmpty()) {
        routeLabel_->setText(QCoreApplication::translate("EChat", "Nessuna conversazione selezionata"));
        return;
    }

    const Conversation conversation = conversations_.conversation(currentConversationId_);
    int recipients = 0;
    int bluetooth = 0;
    int lan = 0;
    int internet = 0;
    int mesh = 0;
    const TransportPolicy policy = selectedPolicy();

    for (const auto &id : conversation.memberIds) {
        if (id == identity_.userId || !peers_.hasPeer(id)) continue;
        ++recipients;
        const Peer peer = peers_.peer(id);
        const RouteState routes = transports_.routesFor(peer);
        bluetooth += routes.bluetooth ? 1 : 0;
        lan += routes.lan ? 1 : 0;
        internet += routes.internet ? 1 : 0;
        if (!routes.bluetooth && !routes.lan && !routes.internet && conversations_.relayPossible(id, policy)) ++mesh;
    }

    if (recipients == 0) {
        routeLabel_->setText(QCoreApplication::translate("EChat", "Nessun destinatario raggiungibile"));
        return;
    }

    routeLabel_->setText(QCoreApplication::translate("EChat", "BT %1/%5 · LAN %2/%5 · Internet %3/%5 · Relay %4/%5")
                             .arg(bluetooth).arg(lan).arg(internet).arg(mesh).arg(recipients));
    refreshDetails();
}

void FullMainWindow::createDirectChat() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Nuova chat EChat"));
    dialog.resize(540, 500);
    QVBoxLayout layout(&dialog);
    auto *info = new QLabel(QCoreApplication::translate("EChat", "Peer conosciuti tramite HELLO firmata"));
    info->setObjectName("mutedLabel");
    QListWidget list;
    for (const auto &peer : peers_.peers()) {
        auto *item = new QListWidgetItem(QStringLiteral("%1\n%2")
                                             .arg(displayNameForPeer(peer)).arg(peer.identityFingerprint), &list);
        item->setData(Qt::UserRole, peer.userId);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout.addWidget(info);
    layout.addWidget(&list, 1);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || !list.currentItem()) return;
    const QString id = conversations_.ensureDirectConversation(list.currentItem()->data(Qt::UserRole).toString());
    refreshConversations();
    selectConversation(id);
}

void FullMainWindow::createGroup() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Nuovo gruppo EChat"));
    dialog.resize(560, 570);
    QVBoxLayout layout(&dialog);
    QLineEdit name;
    name.setPlaceholderText(QCoreApplication::translate("EChat", "Nome gruppo"));
    name.setMaxLength(80);
    QListWidget members;
    members.setSelectionMode(QAbstractItemView::MultiSelection);
    for (const auto &peer : peers_.peers()) {
        auto *item = new QListWidgetItem(displayNameForPeer(peer), &members);
        item->setData(Qt::UserRole, peer.userId);
        item->setToolTip(peer.identityFingerprint);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout.addWidget(&name);
    layout.addWidget(new QLabel(QCoreApplication::translate("EChat", "Membri")));
    layout.addWidget(&members, 1);
    layout.addWidget(&buttons);
    connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    QStringList ids;
    for (auto *item : members.selectedItems()) ids << item->data(Qt::UserRole).toString();
    if (ids.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("EChat"), QCoreApplication::translate("EChat", "Seleziona almeno un altro membro."));
        return;
    }
    const QString id = conversations_.createGroup(name.text(), ids);
    refreshConversations();
    selectConversation(id);
}

void FullMainWindow::manageCurrentGroup() {
    if (currentConversationId_.isEmpty()) return;
    const Conversation conversation = conversations_.conversation(currentConversationId_);
    if (conversation.type != ConversationType::Group) return;

    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Gestisci gruppo — %1").arg(conversation.name));
    dialog.resize(580, 650);
    auto *layout = new QVBoxLayout(&dialog);
    auto *nameEdit = new QLineEdit(conversation.name);
    nameEdit->setMaxLength(80);
    layout->addWidget(new QLabel(QCoreApplication::translate("EChat", "Nome gruppo")));
    layout->addWidget(nameEdit);

    layout->addWidget(new QLabel(QCoreApplication::translate("EChat", "Membri attuali")));
    auto *currentMembers = new QListWidget;
    currentMembers->setSelectionMode(QAbstractItemView::NoSelection);
    for (const auto &id : conversation.memberIds) {
        QString label;
        if (id == identity_.userId) label = QCoreApplication::translate("EChat", "Tu (@%1)").arg(identity_.username);
        else if (peers_.hasPeer(id)) label = QStringLiteral("@%1").arg(displayNameForPeer(peers_.peer(id)));
        else label = id;
        auto *item = new QListWidgetItem(label, currentMembers);
        item->setToolTip(id);
    }
    layout->addWidget(currentMembers, 1);

    layout->addWidget(new QLabel(QCoreApplication::translate("EChat", "Aggiungi persone")));
    auto *available = new QListWidget;
    available->setSelectionMode(QAbstractItemView::MultiSelection);
    int availableCount = 0;
    for (const auto &peer : peers_.peers()) {
        if (conversation.memberIds.contains(peer.userId)) continue;
        auto *item = new QListWidgetItem(QStringLiteral("@%1").arg(displayNameForPeer(peer)), available);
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
    if (conversations_.updateGroup(conversation.id, nameEdit->text(), added, selectedPolicy())) {
        statusLabel_->setText(QCoreApplication::translate("EChat", "Gruppo aggiornato"));
        refreshHeader();
        refreshConversations();
        refreshDetails();
        refreshRouteStatus();
    } else {
        statusLabel_->setText(QCoreApplication::translate("EChat", "Nessuna modifica al gruppo"));
    }
}

void FullMainWindow::openAccountSettings() {
    QDialog dialog(this);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Account EChat"));
    dialog.resize(570, 320);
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
    auto *info = new QLabel(QCoreApplication::translate("EChat", "Light e Full usano lo stesso account locale. Cambiare username non ruota le chiavi."));
    info->setWordWrap(true);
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
    if (next != identity_.username && !conversations_.changeUsername(next)) {
        QMessageBox::warning(this, QStringLiteral("EChat"), QCoreApplication::translate("EChat", "Username non valido o non modificato."));
    }
}

void FullMainWindow::sendFileFromDialog() {
    if (currentConversationId_.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("EChat"), QStringLiteral("Seleziona prima una conversazione."));
        return;
    }
    const QString path = QFileDialog::getOpenFileName(this, QCoreApplication::translate("EChat", "Invia file con EChat"));
    if (path.isEmpty()) return;
    sendFilePath(path);
}

bool FullMainWindow::sendFilePath(const QString &path) {
    if (currentConversationId_.isEmpty() || path.isEmpty()) return false;
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) return false;
    if (!conversations_.sendFile(currentConversationId_, info.absoluteFilePath(), selectedPolicy())) {
        statusLabel_->setText(QCoreApplication::translate("EChat", "File non accodato: limite 64 MiB o file non accessibile"));
        return false;
    }
    statusLabel_->setText(QCoreApplication::translate("EChat", "%1 accodato · E2EE · resume automatico").arg(info.fileName()));
    refreshMessages();
    refreshTransfers();
    return true;
}

void FullMainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (currentConversationId_.isEmpty() || !event->mimeData()->hasUrls()) return;
    for (const auto &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) continue;
        const QFileInfo info(url.toLocalFile());
        if (info.exists() && info.isFile()) {
            event->acceptProposedAction();
            return;
        }
    }
}

void FullMainWindow::dropEvent(QDropEvent *event) {
    if (currentConversationId_.isEmpty() || !event->mimeData()->hasUrls()) return;
    int accepted = 0;
    int rejected = 0;
    int considered = 0;
    for (const auto &url : event->mimeData()->urls()) {
        if (considered >= 16) break;
        if (!url.isLocalFile()) continue;
        ++considered;
        if (sendFilePath(url.toLocalFile())) ++accepted;
        else ++rejected;
    }
    if (accepted > 0) event->acceptProposedAction();
    if (accepted > 1 || rejected > 0)
        statusLabel_->setText(QCoreApplication::translate("EChat", "Drag & drop: %1 file accodati, %2 ignorati").arg(accepted).arg(rejected));
}

void FullMainWindow::openFileFromLink(const QString &transferId) {
    const FileTransfer transfer = conversations_.fileTransfer(transferId);
    if (transfer.id.isEmpty() || transfer.localPath.isEmpty()) return;
    if (transfer.direction == FileTransferDirection::Incoming && transfer.state != QStringLiteral("received")) return;
    QDesktopServices::openUrl(QUrl::fromLocalFile(transfer.localPath));
}

void FullMainWindow::openBluetoothScanner() {
    const auto peerId = discoverDevices(this, peers_, transports_, bluetooth_);
    if (peerId.isEmpty()) return;
    const auto id = conversations_.ensureDirectConversation(peerId);
    refreshConversations();
    selectConversation(id);
}
void FullMainWindow::beginReply(const QString &messageId) {
    if (currentConversationId_.isEmpty() || messageId.isEmpty()) return;
    const Message target = conversations_.message(messageId);
    if (target.id.isEmpty() || target.conversationId != currentConversationId_) return;

    replyToMessageId_ = target.id;
    QString sender = target.senderId == identity_.userId ? QCoreApplication::translate("EChat", "Tu") : target.senderId;
    if (peers_.hasPeer(target.senderId)) sender = displayNameForPeer(peers_.peer(target.senderId));
    QString preview = messagePreview(target);
    if (preview.size() > 120) preview = preview.left(117) + QStringLiteral("...");
    replyLabel_->setText(QCoreApplication::translate("EChat", "Rispondi a %1 · %2").arg(sender, preview));
    replyBar_->setVisible(true);
    messageEdit_->setFocus();
}

void FullMainWindow::cancelReply() {
    replyToMessageId_.clear();
    if (replyLabel_) replyLabel_->clear();
    if (replyBar_) replyBar_->setVisible(false);
}

void FullMainWindow::editMessageFromLink(const QString &messageId) {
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
}

void FullMainWindow::deleteMessageFromLink(const QString &messageId) {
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
