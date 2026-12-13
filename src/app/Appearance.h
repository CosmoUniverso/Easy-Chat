#pragma once
#include <QString>
class QApplication;
namespace ec {
void applyGlobalDarkTheme(QApplication &app);
void applyThemePlugin(QApplication &app, const QString &path);
}
