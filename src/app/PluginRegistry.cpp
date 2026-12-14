#include "app/PluginRegistry.h"
#include "app/PluginRuntime.h"
#include <QDir>
#include <QDirIterator>
#include <QCryptographicHash>
#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace ec {
namespace {
constexpr qint64 maxManifest = 16 * 1024;
constexpr qint64 maxAsset = 2 * 1024 * 1024;
QByteArray readBounded(const QString &path, qint64 limit) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > limit) return {};
    const auto bytes = f.read(limit + 1);
    return bytes.size() <= limit ? bytes : QByteArray{};
}
}
PluginRegistry::PluginRegistry(const QString &root, const QStringList &reserved, bool enabled) {
    if (!enabled) return;
    if (QFileInfo(root).isSymLink()) { errors_ << "linked plugin root"; return; }
    if (root.isEmpty() || !QFileInfo(root).isDir()) return;
    QList<QFileInfo> entries;
    QDirIterator scan(root, QDir::Dirs | QDir::NoDotAndDotDot);
    while (scan.hasNext()) {
        scan.next();
        if (entries.size() >= maxDirectories) { errors_ << "plugin directory limit exceeded; external plugins disabled"; return; }
        entries << scan.fileInfo();
    }
    std::sort(entries.begin(), entries.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.fileName() < b.fileName(); });
    const QRegularExpression localePattern(QStringLiteral("^[a-z]{2,3}(_[A-Za-z0-9]{2,8}){0,2}$"));
    QSet<QString> ids, locales;
    std::size_t counterCount = 0;
    for (const auto &locale : reserved) locales.insert(locale);
    for (const auto &entry : entries) {
        auto fail = [&](const QString &reason) { errors_ << entry.fileName() + ": " + reason; };
        if (entry.isSymLink()) { fail("symlink directory"); continue; }
        const QFileInfo manifest(entry.absoluteFilePath() + "/plugin.json");
        if (!manifest.isFile() || manifest.isSymLink()) { fail("missing or linked manifest"); continue; }
        QJsonParseError err;
        const auto manifestBytes = readBounded(manifest.absoluteFilePath(), maxManifest);
        const auto doc = QJsonDocument::fromJson(manifestBytes, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) { fail("invalid manifest"); continue; }
        const auto o = doc.object();
        DataPlugin p{o.value("id").toString(), o.value("name").toString(), o.value("kind").toString(), {}, o.value("locale").toString(), o.value("event").toString(), {}};
        if (o.value("api").toDouble(-1) != 1 || !validPluginId(p.id.toStdString()) || p.name.isEmpty() || p.name.size() > 128 || ids.contains(p.id)) {
            fail("unsupported API, invalid or duplicate id"); continue;
        }
        if (p.kind == "counter") {
            PluginEvent event;
            if (counterCount >= PluginRuntime::maxPlugins || o.value("action").toString() != "count" ||
                o.value("permission").toString() != "events.aggregate" || o.contains("file") ||
                !parsePluginEvent(p.event.toStdString(), event)) {
                fail("invalid counter contract or limit exceeded"); continue;
            }
            p.fingerprint = QString::fromLatin1(QCryptographicHash::hash(manifestBytes, QCryptographicHash::Sha256).toHex());
            ++counterCount;
            ids.insert(p.id);
            plugins_ << p;
            continue;
        }
        const auto asset = o.value("file").toString();
        if (asset.isEmpty() || asset == "." || asset == ".." || asset.contains('/') || asset.contains('\\') || asset.contains(':')) {
            fail("asset must be a plain filename"); continue;
        }
        const QFileInfo fi(entry.absoluteFilePath() + "/" + asset);
        if (!fi.isFile() || fi.isSymLink() || fi.size() <= 0 || fi.size() > maxAsset || fi.canonicalPath() != entry.canonicalFilePath()) {
            fail("invalid asset"); continue;
        }
        if (p.kind == "theme") {
            if (fi.suffix() != "qss") { fail("expected qss"); continue; }
        } else if (p.kind == "language") {
            if (fi.suffix() != "qm" || !localePattern.match(p.locale).hasMatch() || locales.contains(p.locale)) {
                fail("invalid or duplicate locale"); continue;
            }
            locales.insert(p.locale);
        } else { fail("unknown plugin kind"); continue; }
        p.file = fi.absoluteFilePath();
        ids.insert(p.id);
        plugins_ << p;
    }
}
QStringList PluginRegistry::languages() const {
    QStringList result;
    for (const auto &p : plugins_) if (p.kind == "language") result << p.locale;
    return result;
}
QString PluginRegistry::theme(const QString &id) const {
    for (const auto &p : plugins_) if (p.kind == "theme" && p.id == id) return p.file;
    return {};
}
QString PluginRegistry::catalog(const QString &locale) const {
    for (const auto &p : plugins_) if (p.kind == "language" && p.locale == locale) return p.file;
    return {};
}
}
