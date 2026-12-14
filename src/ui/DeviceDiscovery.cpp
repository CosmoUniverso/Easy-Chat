#include "ui/DeviceDiscovery.h"
#include "core/PeerManager.h"
#include "transport/TransportManager.h"
#include "transport/bluetooth/BluetoothTransport.h"
#include <QCoreApplication>
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QPair>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

namespace ec {
QString discoverDevices(QWidget *parent, PeerManager &peers, TransportManager &transports,
                        BluetoothTransport &bluetooth) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QCoreApplication::translate("EChat", "Dispositivi e connessioni"));
    dialog.resize(600, 470);
    auto *layout = new QVBoxLayout(&dialog);
    auto *tabs = new QTabWidget(&dialog);
    layout->addWidget(tabs);
    auto *lan = new QWidget(tabs);
    auto *ll = new QVBoxLayout(lan);
    auto *info = new QLabel(QCoreApplication::translate("EChat", "LAN e Wi-Fi: apri EChat su entrambi i dispositivi nella stessa rete. La ricerca è automatica."));
    info->setWordWrap(true);
    auto *status = new QLabel;
    status->setWordWrap(true);
    auto *scanStatus = new QLabel;
    scanStatus->setWordWrap(true);
    auto *list = new QListWidget;
    auto *scan = new QPushButton(QCoreApplication::translate("EChat", "Cerca sulla LAN"));
    auto *chat = new QPushButton(QCoreApplication::translate("EChat", "Apri chat"));
    ll->addWidget(info); ll->addWidget(scan); ll->addWidget(scanStatus); ll->addWidget(status); ll->addWidget(list, 1); ll->addWidget(chat);
    tabs->addTab(lan, QStringLiteral("LAN / Wi-Fi"));
    auto refresh = [&] {
        const auto *selected = list->currentItem();
        const auto selectedId = selected ? selected->data(Qt::UserRole).toString() : QString{};
        auto available = peers.peers();
        std::sort(available.begin(), available.end(), [](const Peer &a, const Peer &b) { return a.userId < b.userId; });
        QList<QPair<QString, QString>> rows;
        for (const auto &p : available) {
            // Only identities accepted by PeerManager and actually reachable by LAN.
            if (p.identityFingerprint.isEmpty() || p.lanHost.isEmpty() || !transports.routesFor(p).lan) continue;
            rows.append({p.userId, QStringLiteral("%1 [%2]\n%3 · %4")
                .arg(p.username.isEmpty() ? p.userId : p.username, p.lanHost,
                     transports.bestRouteDescription(p, TransportPolicy::LanOnly), p.identityFingerprint)});
        }
        bool changed = list->count() != rows.size();
        for (int i = 0; !changed && i < list->count(); ++i)
            changed = list->item(i)->data(Qt::UserRole).toString() != rows[i].first || list->item(i)->text() != rows[i].second;
        if (changed) {
            list->clear();
            for (const auto &row : rows) {
                auto *item = new QListWidgetItem(row.second, list);
                item->setData(Qt::UserRole, row.first);
                if (row.first == selectedId) list->setCurrentItem(item);
            }
        }
        if (!list->currentItem() && list->count() == 1) list->setCurrentRow(0);
        chat->setEnabled(list->currentItem() != nullptr);
        status->setText(list->count() ? QCoreApplication::translate("EChat", "Peer EChat raggiungibili: %1").arg(list->count())
                                     : QCoreApplication::translate("EChat", "Nessun peer LAN raggiungibile. Controlla rete e firewall."));
    };
    QString chosen;
    auto open = [&](QListWidgetItem *item) {
        if (!item) return;
        const auto id = item->data(Qt::UserRole).toString();
        if (!peers.hasPeer(id) || !transports.routesFor(peers.peer(id)).lan) { refresh(); return; }
        chosen = id; dialog.accept();
    };
    QObject::connect(list, &QListWidget::currentItemChanged, &dialog, [chat](QListWidgetItem *item, QListWidgetItem *) { chat->setEnabled(item != nullptr); });
    QObject::connect(chat, &QPushButton::clicked, &dialog, [&] { open(list->currentItem()); });
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dialog, open);
    QObject::connect(scan, &QPushButton::clicked, &dialog, [&] {
        scan->setEnabled(false);
        QTimer::singleShot(1000, scan, [scan] { scan->setEnabled(true); });
        refresh();
        scanStatus->clear();
        if (!transports.requestDiscovery(TransportType::Lan))
            scanStatus->setText(QCoreApplication::translate("EChat", "Discovery LAN non disponibile."));
    });
    // Poll route state, not the persisted reachable flag, to reflect disconnections.
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &dialog, refresh);
    timer.start(1500);
    QObject::connect(&peers, &PeerManager::peerUpdated, &dialog, [&](const Peer &) { refresh(); });

    auto *bt = new QWidget(tabs);
    auto *bl = new QVBoxLayout(bt);
    auto *btInfo = new QLabel(QCoreApplication::translate("EChat", "I dispositivi Bluetooth rilevati potrebbero non eseguire EChat. Associa prima i PC nel sistema operativo."));
    btInfo->setWordWrap(true);
    auto *devices = new QListWidget;
    auto *btScan = new QPushButton(QCoreApplication::translate("EChat", "Cerca dispositivi Bluetooth"));
    auto *btConnect = new QPushButton(QCoreApplication::translate("EChat", "Connetti"));
    btConnect->setEnabled(false);
    bl->addWidget(btInfo); bl->addWidget(btScan); bl->addWidget(devices, 1); bl->addWidget(btConnect);
    tabs->addTab(bt, QStringLiteral("Bluetooth"));
    QObject::connect(btScan, &QPushButton::clicked, &dialog, [&] {
        devices->clear(); btScan->setEnabled(false);
        QTimer::singleShot(1000, btScan, [btScan] { btScan->setEnabled(true); });
        bluetooth.scan();
    });
    QObject::connect(&bluetooth, &BluetoothTransport::deviceFound, &dialog, [devices](const QString &name, const QString &address) {
        for (int i = 0; i < devices->count(); ++i)
            if (devices->item(i)->data(Qt::UserRole).toString() == address) return;
        auto *item = new QListWidgetItem(QStringLiteral("%1 [%2]").arg(name.isEmpty() ? QCoreApplication::translate("EChat", "Senza nome") : name, address), devices);
        item->setData(Qt::UserRole, address);
    });
    QObject::connect(devices, &QListWidget::currentItemChanged, &dialog, [btConnect](QListWidgetItem *item, QListWidgetItem *) { btConnect->setEnabled(item != nullptr); });
    auto connectDevice = [&](QListWidgetItem *item) { if (item) bluetooth.connectToDevice(item->data(Qt::UserRole).toString()); };
    QObject::connect(btConnect, &QPushButton::clicked, &dialog, [&] { connectDevice(devices->currentItem()); });
    QObject::connect(devices, &QListWidget::itemDoubleClicked, &dialog, connectDevice);
    refresh();
    dialog.exec();
    QObject::disconnect(&peers, nullptr, &dialog, nullptr);
    QObject::disconnect(&bluetooth, nullptr, &dialog, nullptr);
    return chosen;
}
}
