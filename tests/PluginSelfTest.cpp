#include "app/PluginRegistry.h"
#include "app/CounterPermissions.h"
#include <QSettings>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <cstdlib>
static void check(bool ok) { if (!ok) std::abort(); }
static void write(const QString &path, const QByteArray &data) {
    QFile f(path); check(f.open(QIODevice::WriteOnly)); check(f.write(data) == data.size());
}
static void plugin(const QString &root, const QString &name, const QByteArray &json, const QString &asset = "style.qss") {
    const auto dir = root + "/" + name;
    check(QDir().mkpath(dir));
    write(dir + "/plugin.json", json);
    write(dir + "/" + asset, "dummy asset");
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir root; check(root.isValid());
    plugin(root.path(), "a", R"({"api":1,"id":"demo","name":"Demo","kind":"theme","file":"style.qss"})");
    plugin(root.path(), "b", R"({"api":1,"id":"demo","name":"Duplicate","kind":"theme","file":"style.qss"})");
    plugin(root.path(), "c", R"({"api":2,"id":"new","name":"New","kind":"theme","file":"style.qss"})");
    plugin(root.path(), "d", R"({"api":1,"id":"escape","name":"Escape","kind":"theme","file":"../style.qss"})");
    plugin(root.path(), "e", R"({"api":1,"id":"native","name":"Native","kind":"native","file":"style.qss"})");
    plugin(root.path(), "f", R"({"api":1,"id":"fr","name":"French","kind":"language","file":"fr.qm","locale":"fr"})", "fr.qm");
    plugin(root.path(), "g", R"({"api":1,"id":"fake-en","name":"Fake English","kind":"language","file":"en.qm","locale":"en"})", "en.qm");
    plugin(root.path(), "h", R"({"api":1,"id":"counter","name":"Counter","kind":"counter","event":"incoming.text","permission":"events.aggregate","action":"count"})");
    plugin(root.path(), "i", R"({"api":1,"id":"bad-counter","name":"Bad","kind":"counter","event":"message.content","permission":"events.aggregate","action":"count"})");
    plugin(root.path(), "j", R"({"api":1,"id":"bad-permission","name":"Bad","kind":"counter","event":"incoming.text","permission":"all","action":"count"})");
    ec::PluginRegistry registry(root.path(), {"system", "it", "en"});
    check(registry.plugins().size() == 3);
    check(registry.errors().size() == 7);
    check(registry.plugins().last().kind == "counter" && registry.plugins().last().event == "incoming.text");
    check(!registry.theme("demo").isEmpty());
    check(registry.theme("missing").isEmpty());
    check(registry.languages() == QStringList{"fr"});
    check(!registry.catalog("fr").isEmpty());
    check(registry.catalog("en").isEmpty());
    const auto counter = registry.plugins().last();
    check(counter.fingerprint.size() == 64);
    QTemporaryDir preferences; check(preferences.isValid());
    const auto settingsPath = preferences.path() + "/settings.ini";
    QSettings settings(settingsPath, QSettings::IniFormat);
    settings.setValue("plugins/counters/counter/incoming.text", true);
    check(!ec::counterApproved(settings, counter)); // old boolean must not grant access
    check(ec::setCounterApproval(settings, counter, true));
    { QSettings reopened(settingsPath, QSettings::IniFormat); check(ec::counterApproved(reopened, counter)); }
    write(root.path() + "/h/plugin.json", R"({"api":1,"id":"counter","name":"Changed","kind":"counter","event":"incoming.text","permission":"events.aggregate","action":"count"})");
    ec::PluginRegistry changed(root.path(), {"system", "it", "en"});
    const auto modified = changed.plugins().last();
    check(modified.fingerprint != counter.fingerprint && !ec::counterApproved(settings, modified));
    check(ec::setCounterApproval(settings, modified, true));
    check(!ec::counterApproved(settings, counter) && ec::counterApproved(settings, modified));
    check(ec::setCounterApproval(settings, modified, false) && !ec::counterApproved(settings, modified));
    check(ec::setCounterApproval(settings, counter, true));
    check(ec::clearCounterApprovals(settings) && !ec::counterApproved(settings, counter));
    QTemporaryDir crowded; check(crowded.isValid());
    for (int i = 0; i <= ec::PluginRegistry::maxDirectories; ++i)
        check(QDir(crowded.path()).mkdir(QString::number(i)));
    ec::PluginRegistry limited(crowded.path(), {});
    check(limited.plugins().isEmpty() && limited.errors().size() == 1);
    ec::PluginRegistry disabled(root.path(), {}, false);
    check(disabled.plugins().isEmpty() && disabled.errors().isEmpty());
    return 0;
}
