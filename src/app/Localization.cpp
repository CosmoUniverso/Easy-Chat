#include "app/Localization.h"
#include "app/PluginRegistry.h"
#include <QApplication>
#include <QDir>
#include <QLocale>
#include <QLibraryInfo>
#include <QDebug>
namespace ec {
QStringList Localization::builtinChoices() {
    QStringList result{"system", "it"};
    for (const auto &file : QDir(":/i18n").entryList({"echat_*.qm"}, QDir::Files, QDir::Name))
        result << file.mid(6, file.size() - 9);
    result.removeDuplicates();
    return result;
}
QStringList Localization::choices(const PluginRegistry &plugins) {
    return builtinChoices() + plugins.languages();
}
Localization::Localization(QApplication &app, const PluginRegistry &plugins, const QString &choice) : app_(app) {
    const auto builtin = builtinChoices();
    QString locale = choice;
    if (locale == "system") {
        const auto system = QLocale::system();
        const auto name = system.name();
        if (system.language() == QLocale::Chinese && system.script() == QLocale::SimplifiedHanScript) locale = "zh_Hans";
        else if (builtin.contains(name)) locale = name;
        else if (system.language() == QLocale::Chinese) locale = "en";
        else locale = name.section('_', 0, 0);
        if (!builtin.contains(locale) || locale == "system") locale = "en";
    }
    // External packs never auto-activate via the system locale.
    if (!choices(plugins).contains(locale) || locale == "system") locale = "it";
    const auto external = plugins.catalog(locale);
    bool loaded = false;
    if (locale != "it") {
        loaded = external.isEmpty()
            ? appTranslator_.load(":/i18n/echat_" + locale + ".qm")
            : appTranslator_.load(external);
        if (!loaded) { qWarning() << "EChat catalog unavailable:" << locale; locale = "it"; }
    } else {
        // Italian catalog translates new English-source extension menu strings.
        loaded = appTranslator_.load(":/i18n/echat_it.qm");
    }
    const auto qtLocale = locale == "zh_Hans" ? QStringLiteral("zh_CN") : locale;
    const auto qtCatalog = "qtbase_" + qtLocale;
    if (qt_.load(":/i18n/" + qtCatalog + ".qm") ||
        qt_.load(qtCatalog, QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app_.installTranslator(&qt_);
    if (loaded) app_.installTranslator(&appTranslator_);
}
Localization::~Localization() {
    app_.removeTranslator(&appTranslator_);
    app_.removeTranslator(&qt_);
}
}
