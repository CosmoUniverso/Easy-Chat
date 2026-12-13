#pragma once
#include <QString>
#include <QStringList>
#include <QList>
namespace ec {
struct DataPlugin { QString id, name, kind, file, locale, event, fingerprint; };
class PluginRegistry {
public:
    static constexpr int maxDirectories = 256;
    explicit PluginRegistry(const QString &root, const QStringList &reservedLocales, bool enabled = true);
    const QList<DataPlugin> &plugins() const { return plugins_; }
    const QStringList &errors() const { return errors_; }
    QStringList languages() const;
    QString theme(const QString &id) const;
    QString catalog(const QString &locale) const;
private:
    QList<DataPlugin> plugins_;
    QStringList errors_;
};
}
