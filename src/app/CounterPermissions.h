#pragma once
#include "app/PluginRegistry.h"
#include "app/PluginRuntime.h"
#include <QSettings>
#include <QRegularExpression>
namespace ec {
// Do not accept system/organization fallback grants; removal must not reveal a fallback.
class CounterGrantScope {
    QSettings &settings_;
    bool previous_;
public:
    explicit CounterGrantScope(QSettings &settings) : settings_(settings), previous_(settings.fallbacksEnabled()) { settings_.setFallbacksEnabled(false); }
    ~CounterGrantScope() { settings_.setFallbacksEnabled(previous_); }
    CounterGrantScope(const CounterGrantScope &) = delete;
    CounterGrantScope &operator=(const CounterGrantScope &) = delete;
};
// No legacy boolean is trusted. The approval is for the exact parsed manifest snapshot.
inline bool validCounterGrant(const DataPlugin &p) {
    static const QRegularExpression hashPattern(QStringLiteral("^[a-f0-9]{64}$"));
    return p.kind == "counter" && validPluginId(p.id.toStdString()) && p.fingerprint.size() == 64 && hashPattern.match(p.fingerprint).hasMatch();
}
inline QString counterGrantKey(const DataPlugin &p) {
    return QStringLiteral("plugins/counterGrantsV3/") + p.id;
}
inline bool counterApproved(QSettings &settings, const DataPlugin &p) {
    const CounterGrantScope scope(settings);
    return validCounterGrant(p) && settings.status() == QSettings::NoError &&
        settings.value(counterGrantKey(p)).toString() == p.fingerprint;
}
inline bool setCounterApproval(QSettings &settings, const DataPlugin &p, bool active) {
    const CounterGrantScope scope(settings);
    if (!validCounterGrant(p)) return false;
    if (active) settings.setValue(counterGrantKey(p), p.fingerprint);
    else settings.remove(counterGrantKey(p));
    settings.remove(QStringLiteral("plugins/counters/") + p.id);
    settings.sync();
    return settings.status() == QSettings::NoError;
}
inline bool clearCounterApprovals(QSettings &settings) {
    const CounterGrantScope scope(settings);
    settings.remove(QStringLiteral("plugins/counterGrantsV3"));
    settings.remove(QStringLiteral("plugins/counters"));
    settings.sync();
    return settings.status() == QSettings::NoError;
}
}
