#pragma once
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <string_view>

namespace ec {
// No message objects, identity, network, filesystem or callbacks cross this API.
enum class PluginEvent { LocalText, IncomingText, LocalFileOffer, IncomingFileOffer };
inline bool parsePluginEvent(std::string_view s, PluginEvent &out) {
    if (s == "local.text") out = PluginEvent::LocalText;
    else if (s == "incoming.text") out = PluginEvent::IncomingText;
    else if (s == "local.file_offer") out = PluginEvent::LocalFileOffer;
    else if (s == "incoming.file_offer") out = PluginEvent::IncomingFileOffer;
    else return false;
    return true;
}
inline bool validPluginEvent(PluginEvent event) noexcept {
    switch (event) {
    case PluginEvent::LocalText: case PluginEvent::IncomingText:
    case PluginEvent::LocalFileOffer: case PluginEvent::IncomingFileOffer: return true;
    }
    return false;
}
inline bool validPluginId(std::string_view id) noexcept {
    auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    if (id.empty() || id.size() > 64 || !alnum(id.front())) return false;
    for (char c : id) if (!alnum(c) && c != '.' && c != '_' && c != '-') return false;
    return true;
}
class PluginRuntime {
    struct Counter { PluginEvent event; bool enabled = false; std::uint64_t count = 0; };
    std::map<std::string, Counter> counters_;
public:
    static constexpr std::size_t maxPlugins = 64;
    bool add(const std::string &id, PluginEvent event) {
        return validPluginId(id) && validPluginEvent(event) && counters_.size() < maxPlugins &&
               counters_.emplace(id, Counter{event}).second;
    }
    bool enable(const std::string &id, bool enabled) {
        auto it = counters_.find(id);
        if (it == counters_.end()) return false;
        if (!enabled) it->second.count = 0;
        it->second.enabled = enabled;
        return true;
    }
    bool enabled(const std::string &id) const {
        auto it = counters_.find(id); return it != counters_.end() && it->second.enabled;
    }
    std::uint64_t count(const std::string &id) const {
        auto it = counters_.find(id); return it == counters_.end() ? 0 : it->second.count;
    }
    bool reset(const std::string &id) {
        auto it = counters_.find(id);
        if (it == counters_.end() || !it->second.enabled) return false;
        it->second.count = 0; return true;
    }
    void revokeAll() noexcept {
        for (auto &[id, counter] : counters_) {
            counter.enabled = false;
            counter.count = 0;
        }
    }
    void publish(PluginEvent event) noexcept {
        for (auto &[id, counter] : counters_) {
            if (counter.enabled && counter.event == event && counter.count < std::numeric_limits<std::uint64_t>::max())
                ++counter.count;
        }
    }
};
}
