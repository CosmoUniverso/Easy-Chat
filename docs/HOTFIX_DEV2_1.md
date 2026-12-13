# DEV2 hotfix 1

Fedora 45 / GCC 16.2.1 / Qt 6.12.1: original DEV2 compiled the core, GUI objects and translations but failed linking EChat because MainWindow::activateConversation was declared but not defined. The defect is also present in the original v0.11.0 archive.

Restore the wrapper with the same semantics as FullMainWindow: ignore empty IDs, delegate to existing selectConversation. Add a static regression check for both definitions. No change to core, relay, plugin code or translations.

Runtime version remains 0.12.0-dev2; hotfix1 identifies the source archive. Static checks and standalone plugin runtime executed; full Qt build/CTest pending external rerun.
