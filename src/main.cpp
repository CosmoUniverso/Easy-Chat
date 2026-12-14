#include <QCoreApplication>
#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/BuiltinTransports.h"
#include "ui/MainWindow.h"
#include "ui/FullMainWindow.h"
#include "app/Appearance.h"
#include "app/Localization.h"
#include "app/PluginRegistry.h"
#include "app/PluginRuntime.h"
#include "app/CounterPermissions.h"
#include "app/ExtensionMenu.h"

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QPalette>
#include <QStyleFactory>
#include <QFile>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenu>
#include <QAction>
#include <QIcon>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QStandardPaths>
#include <QSettings>
#include <QTimer>
#include <QMenuBar>
#ifdef Q_OS_LINUX
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusConnection>
#include <QVariantMap>
#include <QDebug>
#endif
#include <memory>


int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("EasyChat");
    QApplication::setApplicationName("EC");
    const QString legacyDataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QApplication::setApplicationName("EChat");
    QApplication::setApplicationVersion("0.12.0-beta.1");
    QSettings settings;
    const auto args = app.arguments();
#ifdef Q_OS_LINUX
    constexpr bool defaultQuic = false; // new Linux QUIC packaging needs hardware qualification
#else
    constexpr bool defaultQuic = true;
#endif
    if (!qEnvironmentVariableIsSet("ECHAT_DISABLE_QUIC")) {
        const bool enabled = args.contains("--enable-quic") ||
            (!args.contains("--disable-quic") && settings.value("network/quicEnabled", defaultQuic).toBool());
        qputenv("ECHAT_DISABLE_QUIC", enabled ? "0" : "1");
    }
    const QString pluginRoot = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/plugins";
    QDir().mkpath(pluginRoot);
    const ec::PluginRegistry plugins(pluginRoot, ec::Localization::builtinChoices(), !args.contains("--safe-mode"));
    QString language = settings.value("ui/language", "system").toString();
    for (const auto &arg : args) if (arg.startsWith("--language=")) language = arg.mid(11);
    if (!ec::Localization::choices(plugins).contains(language)) language = "system";
    ec::Localization localization(app, plugins, language);
    ec::applyGlobalDarkTheme(app);
    ec::applyThemePlugin(app, plugins.theme(settings.value("plugins/theme").toString()));

    try {
        const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(dataDir);
        const QString databasePath = dataDir + "/echat.sqlite3";
        const QString legacyDatabasePath = legacyDataDir + "/ec.sqlite3";
        if (!QFile::exists(databasePath) && QFile::exists(legacyDatabasePath))
            QFile::copy(legacyDatabasePath, databasePath);

        ec::Database db(databasePath);
        db.migrate();
        ec::CryptoEngine crypto;

        ec::LocalIdentity identity;
        if (db.hasIdentity()) {
            identity = db.loadIdentity();
            if (!crypto.identityValid(identity)) {
                identity = crypto.upgradeIdentity(identity);
                db.saveIdentity(identity);
            }
        } else {
            bool ok = false;
            const QString username = QInputDialog::getText(nullptr, "EChat", QCoreApplication::translate("EChat", "Scegli username locale:"),
                                                           QLineEdit::Normal, {}, &ok).trimmed();
            if (!ok || username.isEmpty()) return 0;
            identity = crypto.createIdentity(username);
            db.saveIdentity(identity);
        }

        ec::PeerManager peers(db);
        ec::BuiltinTransports builtin;
        auto &transports = builtin.manager;
        auto &bluetooth = builtin.bluetooth;
        transports.setIdentity(identity);

        ec::PluginRuntime pluginRuntime;
        ec::ConversationManager conversations(db, crypto, peers, transports, identity);
        conversations.setReadReceiptsEnabled(settings.value("privacy/readReceipts", true).toBool());
        for (const auto &p : plugins.plugins()) {
            if (p.kind != "counter") continue;
            ec::PluginEvent event;
            const auto id = p.id.toStdString();
            if (ec::parsePluginEvent(p.event.toStdString(), event) && pluginRuntime.add(id, event)) {
                pluginRuntime.enable(id, ec::counterApproved(settings, p));
            }
        }
        QObject::connect(&conversations, &ec::ConversationManager::messageAdded, &conversations,
            [&pluginRuntime, localId = identity.userId](const ec::Message &message) {
                const bool local = message.senderId == localId;
                if (message.kind == QStringLiteral("text"))
                    pluginRuntime.publish(local ? ec::PluginEvent::LocalText : ec::PluginEvent::IncomingText);
                else if (message.kind == QStringLiteral("file"))
                    pluginRuntime.publish(local ? ec::PluginEvent::LocalFileOffer : ec::PluginEvent::IncomingFileOffer);
            });
        ec::MainWindow lightWindow(identity, crypto, peers, conversations, transports, bluetooth);
        ec::FullMainWindow fullWindow(identity, crypto, peers, conversations, transports, bluetooth);

        ec::addExtensionMenu(lightWindow, settings, plugins, pluginRuntime);
        ec::addExtensionMenu(fullWindow, settings, plugins, pluginRuntime);
        bluetooth.setAutomaticDiscovery(settings.value("network/bluetoothAutoDiscovery", true).toBool());
        QObject::connect(&peers, &ec::PeerManager::peerUpdated, &app, [&](const ec::Peer &peer) {
            // Defer hardware calls outside the HELLO/database signal stack.
            const auto id = peer.userId;
            QTimer::singleShot(0, &bluetooth, [&, id] {
                if (peers.hasPeer(id)) bluetooth.requestAutomaticConnection(peers.peer(id));
            });
        });
        auto addNetworkSettings = [&](QMainWindow &window) {
            auto *menu = window.menuBar()->addMenu(QCoreApplication::translate("EChat", "Connessioni"));
            auto *automatic = menu->addAction(QCoreApplication::translate("EChat", "Ricerca Bluetooth automatica"));
            automatic->setCheckable(true); automatic->setChecked(settings.value("network/bluetoothAutoDiscovery", true).toBool());
            QObject::connect(automatic, &QAction::toggled, &window, [&](bool on) {
                settings.setValue("network/bluetoothAutoDiscovery", on); bluetooth.setAutomaticDiscovery(on);
            });
            auto *notificationsEnabled = menu->addAction(QCoreApplication::translate("EChat", "Notifiche desktop"));
            notificationsEnabled->setCheckable(true); notificationsEnabled->setChecked(settings.value("notifications/enabled", true).toBool());
            QObject::connect(notificationsEnabled, &QAction::toggled, &window, [&](bool on) { settings.setValue("notifications/enabled", on); });
            auto *quic = menu->addAction(QCoreApplication::translate("EChat", "QUIC (riavvio richiesto)"));
            quic->setCheckable(true); quic->setChecked(settings.value("network/quicEnabled", defaultQuic).toBool());
            QObject::connect(quic, &QAction::toggled, &window, [&](bool on) { settings.setValue("network/quicEnabled", on); });
            auto *receipts = menu->addAction(QCoreApplication::translate("EChat", "Conferme di lettura"));
            receipts->setCheckable(true); receipts->setChecked(settings.value("privacy/readReceipts", true).toBool());
            QObject::connect(receipts, &QAction::toggled, &window, [&](bool on) { settings.setValue("privacy/readReceipts", on); conversations.setReadReceiptsEnabled(on); });
            QObject::connect(menu, &QMenu::aboutToShow, &window, [&, automatic, receipts, notificationsEnabled, quic] {
                quic->setChecked(settings.value("network/quicEnabled", defaultQuic).toBool());
                notificationsEnabled->setChecked(settings.value("notifications/enabled", true).toBool());
                automatic->setChecked(settings.value("network/bluetoothAutoDiscovery", true).toBool());
                receipts->setChecked(settings.value("privacy/readReceipts", true).toBool());
            });
        };
        addNetworkSettings(lightWindow); addNetworkSettings(fullWindow);
        QTimer viewedTimer;
        viewedTimer.setInterval(500);
        QObject::connect(&viewedTimer, &QTimer::timeout, &app, [&] {
            const bool enabled = settings.value("privacy/readReceipts", true).toBool();
            lightWindow.confirmVisibleConversation(enabled); fullWindow.confirmVisibleConversation(enabled);
        });
        viewedTimer.start();
        // A paired device need not be discoverable to reconnect via a known address.
        // Rotate through a bounded number of known peers; the transport throttles attempts.
        QTimer knownBluetoothTimer; knownBluetoothTimer.setInterval(15000);
        qsizetype knownBluetoothCursor = 0;
        auto reconnectKnown = [&] {
            if (!settings.value("network/bluetoothAutoDiscovery", true).toBool()) return;
            const auto known = peers.peers();
            if (known.isEmpty()) return;
            const auto count = qMin<qsizetype>(8, known.size());
            for (qsizetype i=0; i<count; ++i) {
                knownBluetoothCursor %= known.size();
                bluetooth.requestAutomaticConnection(known.at(knownBluetoothCursor++));
            }
        };
        QObject::connect(&knownBluetoothTimer, &QTimer::timeout, &app, reconnectKnown);
        knownBluetoothTimer.start();
        QTimer::singleShot(2000, &knownBluetoothTimer, reconnectKnown);
        QString uiMode = settings.value(QStringLiteral("ui/mode"), QStringLiteral("light")).toString().toLower();
        if (args.contains(QStringLiteral("--full")) || args.contains(QStringLiteral("--ui=full"))) uiMode = QStringLiteral("full");
        if (args.contains(QStringLiteral("--light")) || args.contains(QStringLiteral("--ui=light"))) uiMode = QStringLiteral("light");

        auto showFull = [&](const QString &conversationId) {
            if (!conversationId.isEmpty()) fullWindow.activateConversation(conversationId);
            fullWindow.show();
            fullWindow.raise();
            fullWindow.activateWindow();
            lightWindow.hide();
            settings.setValue(QStringLiteral("ui/mode"), QStringLiteral("full"));
        };
        auto showLight = [&](const QString &conversationId) {
            if (!conversationId.isEmpty()) lightWindow.activateConversation(conversationId);
            lightWindow.show();
            lightWindow.raise();
            lightWindow.activateWindow();
            fullWindow.hide();
            settings.setValue(QStringLiteral("ui/mode"), QStringLiteral("light"));
        };

        QObject::connect(&lightWindow, &ec::MainWindow::requestFullMode, &app, showFull);
        QObject::connect(&fullWindow, &ec::FullMainWindow::requestLightMode, &app, showLight);

        QString lastNotificationConversationId;
        QSystemTrayIcon *tray = nullptr;
        if (QSystemTrayIcon::isSystemTrayAvailable()) {
            QIcon trayIcon = QIcon::fromTheme(QStringLiteral("mail-message-new"));
            if (trayIcon.isNull()) trayIcon = app.style()->standardIcon(QStyle::SP_MessageBoxInformation);
            tray = new QSystemTrayIcon(trayIcon, &app);
            tray->setToolTip(QStringLiteral("EChat"));

            auto *trayMenu = new QMenu;
            auto *openFullAction = trayMenu->addAction(QCoreApplication::translate("EChat", "Apri EChat Full"));
            auto *openLightAction = trayMenu->addAction(QCoreApplication::translate("EChat", "Apri EChat Light"));
            trayMenu->addSeparator();
            auto *notificationsAction = trayMenu->addAction(QCoreApplication::translate("EChat", "Notifiche desktop"));
            notificationsAction->setCheckable(true);
            notificationsAction->setChecked(settings.value(QStringLiteral("notifications/enabled"), true).toBool());
            trayMenu->addSeparator();
            auto *quitAction = trayMenu->addAction(QCoreApplication::translate("EChat", "Esci"));
            tray->setContextMenu(trayMenu);
            QObject::connect(trayMenu, &QMenu::aboutToShow, &app, [&, notificationsAction] { notificationsAction->setChecked(settings.value("notifications/enabled", true).toBool()); });

            QObject::connect(openFullAction, &QAction::triggered, &app, [&] { showFull(QString{}); });
            QObject::connect(openLightAction, &QAction::triggered, &app, [&] { showLight(QString{}); });
            QObject::connect(notificationsAction, &QAction::toggled, &app, [&](bool enabled) {
                settings.setValue(QStringLiteral("notifications/enabled"), enabled);
            });
            QObject::connect(quitAction, &QAction::triggered, &app, [&] { app.quit(); });
            QObject::connect(tray, &QSystemTrayIcon::messageClicked, &app, [&] {
                const QString preferred = settings.value(QStringLiteral("ui/mode"), QStringLiteral("light")).toString();
                if (preferred == QStringLiteral("full")) showFull(lastNotificationConversationId);
                else showLight(lastNotificationConversationId);
            });
            QObject::connect(tray, &QSystemTrayIcon::activated, &app, [&](QSystemTrayIcon::ActivationReason reason) {
                if (reason != QSystemTrayIcon::Trigger && reason != QSystemTrayIcon::DoubleClick) return;
                const QString preferred = settings.value(QStringLiteral("ui/mode"), QStringLiteral("light")).toString();
                if (preferred == QStringLiteral("full")) showFull(QString{});
                else showLight(QString{});
            });
            auto *notificationTimer = new QTimer(tray);
            notificationTimer->setSingleShot(true);
            notificationTimer->setInterval(500);
            const auto titleState = std::make_shared<QString>();
            const auto bodyState = std::make_shared<QString>();
            QObject::connect(notificationTimer, &QTimer::timeout, tray,
                [tray, &settings, titleState, bodyState] {
                    if (settings.value("notifications/enabled", true).toBool() && !bodyState->isEmpty()) {
#ifndef Q_OS_LINUX
                        tray->showMessage(*titleState, *bodyState, QSystemTrayIcon::Information, 5000);
#endif
                    }
                    bodyState->clear();
                });
            QObject::connect(&conversations, &ec::ConversationManager::messageAdded, &app,
                [&, notificationsAction, notificationTimer, titleState, bodyState](const ec::Message &message) {
                if (!tray || args.contains("--no-notifications") || !settings.value("notifications/enabled", true).toBool() || message.senderId == identity.userId) return;
                if (message.kind != QStringLiteral("text") && message.kind != QStringLiteral("file")) return;

                const bool alreadyVisible =
                    (fullWindow.isVisible() && fullWindow.isActiveWindow() && fullWindow.currentConversationId() == message.conversationId) ||
                    (lightWindow.isVisible() && lightWindow.isActiveWindow() && lightWindow.currentConversationId() == message.conversationId);
                if (alreadyVisible) return;

                lastNotificationConversationId = message.conversationId;
                const ec::Conversation conversation = conversations.conversation(message.conversationId);
                QString sender = message.senderId;
                if (peers.hasPeer(message.senderId)) sender = peers.peer(message.senderId).username;
                if (sender.trimmed().isEmpty()) sender = message.senderId.left(12);

                QString title = conversation.name.trimmed();
                if (title.isEmpty()) title = QStringLiteral("EChat");
                QString body = message.kind == QStringLiteral("file")
                    ? QCoreApplication::translate("EChat", "%1 ha inviato 📎 %2").arg(sender, message.fileName)
                    : QStringLiteral("%1: %2").arg(sender, message.text.simplified());
                if (body.size() > 180) body = body.left(177) + QStringLiteral("...");
                *titleState = title;
                *bodyState = body;
                if (!notificationTimer->isActive()) notificationTimer->start();
            });
            tray->show();
        }

#ifdef Q_OS_LINUX
        // Desktop notifications work even where no system tray implementation exists.
        QTimer linuxNoticeTimer; linuxNoticeTimer.setSingleShot(true); linuxNoticeTimer.setInterval(500);
        QString linuxNoticeTitle, linuxNoticeBody;
        QObject::connect(&linuxNoticeTimer, &QTimer::timeout, &app, [&] {
            if (!settings.value("notifications/enabled", true).toBool() || linuxNoticeBody.isEmpty()) return;
            const auto title = linuxNoticeTitle, body = linuxNoticeBody;
            auto message = QDBusMessage::createMethodCall("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                                        "org.freedesktop.Notifications", "Notify");
            message.setArguments(QVariantList{QStringLiteral("EChat"), uint(0), QStringLiteral("mail-message-new"),
                title, body, QStringList{}, QVariantMap{}, 5000});
            auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message, 5000), &app);
            QObject::connect(watcher, &QDBusPendingCallWatcher::finished, &app, [tray, &settings, title, body](QDBusPendingCallWatcher *w) {
                QDBusPendingReply<uint> reply = *w;
                if (reply.isError()) {
                    qWarning() << "EChat Linux notification:" << reply.error().name() << reply.error().message();
                    if (settings.value("notifications/enabled", true).toBool() && tray && QSystemTrayIcon::supportsMessages())
                        tray->showMessage(title, body, QSystemTrayIcon::Information, 5000);
                }
                w->deleteLater();
            });
            linuxNoticeBody.clear();
        });
        QObject::connect(&conversations, &ec::ConversationManager::messageAdded, &app, [&](const ec::Message &message) {
            if (args.contains("--no-notifications") || !settings.value("notifications/enabled", true).toBool() ||
                message.senderId == identity.userId || (message.kind != "text" && message.kind != "file")) return;
            if ((fullWindow.isVisible() && fullWindow.isActiveWindow() && fullWindow.currentConversationId() == message.conversationId) ||
                (lightWindow.isVisible() && lightWindow.isActiveWindow() && lightWindow.currentConversationId() == message.conversationId)) return;
            linuxNoticeTitle = conversations.conversation(message.conversationId).name;
            linuxNoticeBody = (message.kind == "file" ? message.fileName : message.text).simplified().left(180).toHtmlEscaped();
            if (!linuxNoticeTimer.isActive()) linuxNoticeTimer.start();
        });
#endif
        if (uiMode == QStringLiteral("full")) showFull(QString{});
        else showLight(QString{});

        transports.startAll();
        const int rc = app.exec();
        transports.stopAll();
        return rc;
    } catch (const std::exception &e) {
        QMessageBox::critical(nullptr, "EChat", QCoreApplication::translate("EChat", "Errore fatale: %1").arg(QString::fromUtf8(e.what())));
        return 1;
    }
}
