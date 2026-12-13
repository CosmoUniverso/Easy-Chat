#include "cli/CliController.h"
#include "core/ConversationManager.h"
#include "core/PeerManager.h"
#include "crypto/CryptoEngine.h"
#include "storage/Database.h"
#include "transport/BuiltinTransports.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QStandardPaths>
#include <QSettings>
#include <iostream>
#include <string>
#include <thread>

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("EasyChat");
    QCoreApplication::setApplicationName("EC");
    const QString legacyDataDir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QCoreApplication::setApplicationName("EChat");
    QCoreApplication::setApplicationVersion("0.12.0-dev4.7-experimental");

    try {
        const QString dataDir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        QDir().mkpath(dataDir);
        const QString databasePath=dataDir+"/echat.sqlite3";
        const QString legacyDatabasePath=legacyDataDir+"/ec.sqlite3";
        if(!QFile::exists(databasePath) && QFile::exists(legacyDatabasePath)) QFile::copy(legacyDatabasePath,databasePath);
        ec::Database db(databasePath); db.migrate();
        ec::CryptoEngine crypto; ec::LocalIdentity identity;
        if(db.hasIdentity()){
            identity=db.loadIdentity();
            if(!crypto.identityValid(identity)){ identity=crypto.upgradeIdentity(identity); db.saveIdentity(identity); }
        } else {
            std::cout << "Username locale EChat: " << std::flush;
            std::string name; std::getline(std::cin,name); if(name.empty()) return 0;
            identity=crypto.createIdentity(QString::fromStdString(name)); db.saveIdentity(identity);
        }

        ec::PeerManager peers(db); ec::BuiltinTransports builtin;
        auto &transports = builtin.manager; auto &bluetooth = builtin.bluetooth;
        transports.setIdentity(identity);
        QSettings settings;
        bluetooth.setAutomaticDiscovery(settings.value("network/bluetoothAutoDiscovery", true).toBool());
#ifdef Q_OS_LINUX
        if (!qEnvironmentVariableIsSet("ECHAT_DISABLE_QUIC")) qputenv("ECHAT_DISABLE_QUIC", settings.value("network/quicEnabled", false).toBool() ? "0" : "1");
#endif
        ec::ConversationManager conversations(db,crypto,peers,transports,identity);
        conversations.setReadReceiptsEnabled(settings.value("privacy/readReceipts", true).toBool());
        ec::CliController cli(identity,crypto,peers,conversations,transports,bluetooth);

        std::cout << "EChat CLI 0.12.0-dev4.7 - SPERIMENTALE\nDigita 'help'.\n> " << std::flush;
        transports.startAll();

        std::thread input([&cli] {
            std::string line;
            while(std::getline(std::cin,line)){
                const QString qline=QString::fromStdString(line);
                QMetaObject::invokeMethod(&cli,[&cli,qline]{ cli.execute(qline); },Qt::QueuedConnection);
                std::cout << "> " << std::flush;
            }
            QMetaObject::invokeMethod(QCoreApplication::instance(),"quit",Qt::QueuedConnection);
        });
        input.detach();
        const int rc=app.exec(); transports.stopAll(); return rc;
    } catch(const std::exception &e){
        std::cerr << "EChat CLI fatal: " << e.what() << std::endl; return 1;
    }
}
