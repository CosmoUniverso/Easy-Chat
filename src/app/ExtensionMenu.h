#pragma once
class QMainWindow;
class QSettings;
namespace ec {
class PluginRegistry;
class PluginRuntime;
void addExtensionMenu(QMainWindow &window, QSettings &settings, const PluginRegistry &plugins, PluginRuntime &runtime);
}
