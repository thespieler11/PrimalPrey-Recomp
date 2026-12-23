#pragma once

#include "ui/career_flow.hpp"

#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace pp::ui {

// Deterministic action/transition transcript entry for M5 UI integration tests
// and future frontend harnesses. Renderer-agnostic and strictly in-memory.
struct ScreenFlowTraceEntry {
    ScreenId fromScreen = ScreenId::MainMenu;
    ScreenId toScreen = ScreenId::MainMenu;
    std::string actionId;
    std::string payload;
    bool ok = true;
    std::string message;
};

class ScreenFlowTrace {
public:
    void record(ScreenId fromScreen,
                ScreenId toScreen,
                std::string_view actionId,
                std::string_view payload,
                bool ok,
                std::string_view message = {}) {
        ScreenFlowTraceEntry entry;
        entry.fromScreen = fromScreen;
        entry.toScreen = toScreen;
        entry.actionId = std::string(actionId);
        entry.payload = std::string(payload);
        entry.ok = ok;
        entry.message = std::string(message);
        entries_.push_back(std::move(entry));
    }

    const std::vector<ScreenFlowTraceEntry>& entries() const noexcept { return entries_; }
    std::size_t size() const noexcept { return entries_.size(); }
    bool empty() const noexcept { return entries_.empty(); }
    void clear() noexcept { entries_.clear(); }

    std::size_t failureCount() const noexcept {
        std::size_t count = 0;
        for (const auto& entry : entries_) {
            if (!entry.ok) {
                ++count;
            }
        }
        return count;
    }

    std::string formatTranscript() const {
        std::ostringstream os;
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            const auto& e = entries_[i];
            os << i << ": " << screenName(e.fromScreen) << " --[" << escapeLineField(e.actionId);
            if (!e.payload.empty()) {
                os << "(" << escapeLineField(e.payload) << ")";
            }
            os << "]--> " << screenName(e.toScreen) << " [" << (e.ok ? "OK" : "FAIL") << "]";
            if (!e.message.empty()) {
                os << " " << escapeLineField(e.message);
            }
            os << '\n';
        }
        return os.str();
    }

private:
    static std::string escapeLineField(std::string_view value) {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(value.size());
        for (const char ch : value) {
            const auto byte = static_cast<unsigned char>(ch);
            if (ch == '\r') {
                out += "\\r";
            } else if (ch == '\n') {
                out += "\\n";
            } else if (ch == '\t') {
                out += "\\t";
            } else if (ch == '\0') {
                out += "\\0";
            } else if (byte < 0x20u || byte == 0x7Fu) {
                out += "\\x";
                out.push_back(kHex[(byte >> 4) & 0x0Fu]);
                out.push_back(kHex[byte & 0x0Fu]);
            } else {
                out.push_back(ch);
            }
        }
        return out;
    }

    std::vector<ScreenFlowTraceEntry> entries_;
};

} // namespace pp::ui
