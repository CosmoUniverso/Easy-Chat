#include "app/PluginRuntime.h"
#include <cstdlib>
#include <iostream>
using namespace ec;
static void check(bool result, const char *name) { if (!result) { std::cerr << name << '\n'; std::abort(); } }
int main() {
    PluginEvent event{};
    check(parsePluginEvent("incoming.text", event) && event == PluginEvent::IncomingText, "parse incoming");
    check(parsePluginEvent("local.text", event) && event == PluginEvent::LocalText, "parse local");
    check(parsePluginEvent("incoming.file_offer", event) && event == PluginEvent::IncomingFileOffer, "parse offer");
    check(parsePluginEvent("local.file_offer", event) && event == PluginEvent::LocalFileOffer, "parse local offer");
    check(!parsePluginEvent("message.content", event), "reject forbidden");
    PluginRuntime runtime;
    check(runtime.add("a", PluginEvent::IncomingText), "add");
    check(!runtime.add("a", PluginEvent::LocalText), "duplicate");
    check(!runtime.add("", event), "empty id");
    check(!runtime.add(std::string(65, 'x'), event), "long id");
    check(!runtime.add("a/b", event) && !runtime.add("A", event), "invalid id");
    check(!runtime.add("bad-event", static_cast<PluginEvent>(99)), "invalid event enum");
    runtime.publish(PluginEvent::IncomingText);
    check(runtime.count("a") == 0 && !runtime.enabled("a"), "disabled default");
    check(!runtime.enable("missing", true) && !runtime.reset("missing"), "unknown plugin");
    check(runtime.enable("a", true), "enable");
    check(runtime.add("b", PluginEvent::LocalText) && runtime.enable("b", true), "second plugin");
    check(runtime.add("c", PluginEvent::IncomingText) && runtime.enable("c", true), "same event subscriber");
    runtime.publish(PluginEvent::IncomingText); runtime.publish(PluginEvent::IncomingText);
    runtime.publish(PluginEvent::LocalText); runtime.publish(PluginEvent::IncomingFileOffer);
    check(runtime.count("a") == 2 && runtime.count("b") == 1 && runtime.count("c") == 2, "dispatch isolation");
    check(runtime.reset("a") && runtime.count("a") == 0 && runtime.count("c") == 2, "isolated reset");
    runtime.enable("a", false); runtime.publish(PluginEvent::IncomingText);
    check(!runtime.enabled("a") && runtime.count("a") == 0 && !runtime.reset("a") && runtime.count("c") == 3, "revoke");
    runtime.enable("a", true); runtime.publish(PluginEvent::IncomingText);
    check(runtime.count("a") == 1, "fresh session after revoke");
    runtime.revokeAll();
    runtime.publish(PluginEvent::IncomingText);
    runtime.publish(PluginEvent::LocalText);
    for (const auto *id : {"a", "b", "c"}) check(!runtime.enabled(id) && runtime.count(id) == 0, "global revoke");
    check(runtime.enable("b", true), "reenable after global revoke");
    runtime.publish(PluginEvent::LocalText);
    check(runtime.count("b") == 1 && runtime.count("a") == 0, "selective reenable");
    for (std::size_t i = 3; i < PluginRuntime::maxPlugins; ++i) check(runtime.add("p"+std::to_string(i), event), "capacity");
    check(!runtime.add("overflow", event), "bounded capacity");
    std::cout << "PluginRuntime: all assertions passed\n";
}
