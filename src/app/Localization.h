#pragma once
#include <QString>
#include <QStringList>
#include <QTranslator>
class QApplication;
namespace ec {
class PluginRegistry;
class Localization {
public:
    Localization(QApplication &app, const PluginRegistry &plugins, const QString &choice);
    ~Localization();
    static QStringList builtinChoices();
    static QStringList choices(const PluginRegistry &plugins);
private:
    QApplication &app_;
    QTranslator qt_, appTranslator_;
};
}
