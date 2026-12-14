#include "app/ExtensionMenu.h"
#include "app/PluginRegistry.h"
#include "app/PluginRuntime.h"
#include "app/CounterPermissions.h"
#include "app/Localization.h"
#include <QAction>
#include <QCoreApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QEvent>
namespace ec {
void addExtensionMenu(QMainWindow &window, QSettings &settings, const PluginRegistry &plugins, PluginRuntime &runtime) {
    auto *menu = window.menuBar()->addMenu(QCoreApplication::translate("Extensions", "Settings"));
    auto *languages = menu->addMenu(QCoreApplication::translate("Extensions", "Language (restart required)"));
    auto *themes = menu->addMenu(QCoreApplication::translate("Extensions", "Theme plugin (restart required)"));
    auto addChoice = [&](QMenu *target, const QString &key, const QString &value, const QString &label) {
        auto *action = target->addAction(label);
        action->setCheckable(true);
        QObject::connect(target, &QMenu::aboutToShow, action, [&settings, key, value, action] {
            action->setChecked(settings.value(key, key == "ui/language" ? QStringLiteral("system") : QString{}).toString() == value);
        });
        QObject::connect(action, &QAction::triggered, &window, [&settings, &window, key, value] {
            settings.setValue(key, value);
            settings.sync();
            QMessageBox::information(&window, "EChat", QCoreApplication::translate("Extensions", "Restart EChat to apply changes."));
        });
    };
    for (const auto &lang : Localization::choices(plugins)) {
        QString label = lang;
        if (lang == "system") label = QCoreApplication::translate("Extensions", "System default");
        else if (lang == "it") label = "Italiano";
        else if (lang == "en") label = "English";
        else if (lang == "es") label = QString::fromUtf8("Español");
        else if (lang == "zh_Hans") label = QString::fromUtf8("简体中文");
        else for (const auto &p : plugins.plugins()) if (p.kind == "language" && p.locale == lang) label = p.name;
        addChoice(languages, "ui/language", lang, label);
    }
    addChoice(themes, "plugins/theme", {}, QCoreApplication::translate("Extensions", "Default"));
    for (const auto &p : plugins.plugins()) if (p.kind == "theme") addChoice(themes, "plugins/theme", p.id, p.name);
    auto *counters = menu->addMenu(QCoreApplication::translate("Extensions", "Event counters"));
    for (const auto &p : plugins.plugins()) {
        if (p.kind != "counter") continue;
        const auto id = p.id.toStdString();
        auto *sub = counters->addMenu(p.name);
        auto *enable = sub->addAction(QCoreApplication::translate("Extensions", "Enable event counting"));
        enable->setCheckable(true);
        auto *value = sub->addAction(QString{});
        value->setEnabled(false);
        auto *reset = sub->addAction(QCoreApplication::translate("Extensions", "Reset counter"));
        QObject::connect(sub, &QMenu::aboutToShow, sub, [&runtime, id, enable, value, reset] {
            const bool active = runtime.enabled(id);
            enable->setChecked(active);
            value->setText(QCoreApplication::translate("Extensions", "Session count: %1").arg(static_cast<qulonglong>(runtime.count(id))));
            reset->setEnabled(active);
        });
        QObject::connect(enable, &QAction::triggered, &window, [&runtime, &settings, &window, id, p, enable](bool active) {
            if (active && QMessageBox::question(&window, "EChat",
                QCoreApplication::translate("Extensions", "Allow this plugin to count event %1? No message content is shared.").arg(p.event),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
                enable->setChecked(false); return;
            }
            if (!active) runtime.enable(id, false); // immediate, even if persistence fails
            const bool saved = setCounterApproval(settings, p, active);
            if (active) runtime.enable(id, saved);
            enable->setChecked(runtime.enabled(id));
            if (!saved) QMessageBox::warning(&window, "EChat", QCoreApplication::translate("Extensions", "Could not save plugin permissions. Use safe mode on restart."));
        });
        QObject::connect(reset, &QAction::triggered, &window, [&runtime, id, value] {
            if (runtime.reset(id)) value->setText(QCoreApplication::translate("Extensions", "Session count: %1").arg(0));
        });
    }
    counters->setEnabled(!counters->isEmpty());
    auto *revoke = menu->addAction(QCoreApplication::translate("Extensions", "Revoke all counter permissions"));
    QObject::connect(revoke, &QAction::triggered, &window, [&runtime, &settings, &window] {
        if (QMessageBox::question(&window, "EChat", QCoreApplication::translate("Extensions", "Disable all counters and erase their saved permissions?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        runtime.revokeAll();
        if (!clearCounterApprovals(settings))
            QMessageBox::warning(&window, "EChat", QCoreApplication::translate("Extensions", "Could not save plugin permissions. Use safe mode on restart."));
    });
    auto *info = menu->addAction(QCoreApplication::translate("Extensions", "Plugin diagnostics"));
    const auto errors = plugins.errors();
    QObject::connect(info, &QAction::triggered, &window, [&window, errors] {
        QMessageBox::information(&window, "EChat", errors.isEmpty() ? QCoreApplication::translate("Extensions", "No plugin errors.") : errors.join('\n'));
    });
}
}
