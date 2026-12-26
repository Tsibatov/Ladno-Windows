#pragma once
#include "editor.hpp"
#include "web-target.hpp"
#include <functional>
#include <memory>

namespace ladno {
struct Continuation {
    int count{};
    bool delimited{};
    explicit operator bool() const { return count > 0; }
};

// UI Automation has no atomic range-write method. Keep the optional browser
// adapter separate from the native path and bind its lifetime to the worker.
class BrowserEditor {
    struct State;
    std::unique_ptr<State> state;
public:
    BrowserEditor();
    ~BrowserEditor();
    bool active() const { return bool(state); }
    void disconnect();
    void prepare(const Focus& ctx, WebTarget target);
    void forget();
    std::optional<Edit> replace(const Focus& ctx, WebTarget target, bool manual, const Edit* inverse,
                                Clock::time_point deadline, const TypedWords& typed,
                                const std::function<bool()>& current,
                                const std::function<bool(int)>& delay,
                                const std::function<Continuation()>& continued,
                                const std::function<bool()>& reserveEdit);
};
} // namespace ladno
