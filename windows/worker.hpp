#pragma once
#include "editor.hpp"
#include "browser.hpp"
#include "resources.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <utility>

namespace ladno {
enum class Action { automatic, manual, undo, prepare };
constexpr UINT dictionaryStatus = WM_APP + 2;
constexpr UINT testFinished = WM_APP + 3;
constexpr UINT layoutFailed = WM_APP + 4;
constexpr UINT webIdle = WM_APP + 5;
constexpr UINT wordSuggested = WM_APP + 6;

struct Job {
    Focus focus;
    Action action;
    uint64_t generation;
    Clock::time_point started;
    WebTarget web;
    uint64_t id;
    bool followsWrite;
    TypedWords typed{};
};

// Input-thread only. Remember up to two pending word lengths across spaces,
// never text. This is a short recovery window, not a document scan.
struct TypingRun {
    unsigned length{};
    TypedWords recent{};
    Focus focus{};
    Clock::time_point lastSpace{};

    void append() {
        if (!length && recent[0] && Clock::now() - lastSpace > 650ms) recent = {};
        if (length <= 64) ++length;
    }

    TypedWords finish(const Focus& ctx, Clock::time_point now) {
        if (focus != ctx || now - lastSpace > 2s || length < 2 || length > 64) recent = {};
        if (length >= 2 && length <= 64) recent = {length, recent[0], recent[1]};
        length = 0;
        lastSpace = now;
        focus = ctx;
        return recent;
    }
};

struct Undo {
    Focus focus;
    Edit inverse;
    HKL previous;
    uint64_t generation;
};

inline DWORD inputTime() {
    LASTINPUTINFO info{sizeof(info)};
    return GetLastInputInfo(&info) ? info.dwTime : 0;
}

// A single editor worker owns the recognizer and undo record. There is only
// one pending slot. New input supersedes old work even during a slow SendMessage.
class Worker {
    HWND owner, fixture;
    fs::path personal;
    HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                           TIMER_MODIFY_STATE | SYNCHRONIZE);
    std::mutex mutex;
    std::optional<Job> slot;
    // An undo remains a single request from enqueue through completion.
    // A web selection also needs a chance to settle before it can be undone.
    std::optional<Job> protectedJob;
    TypingRun typing;
    uint64_t nextId = 0;
    struct VocabularyRequest { bool expanded; std::string rules; };
    std::optional<VocabularyRequest> reload;
    UndoHistory history;
    std::wstring suggestion;
    std::atomic<uint64_t> generation{}, lastBarrier{}, lastSpace{};
    std::atomic_bool stopping{}, hasUndo{}, waiting{};
    std::thread thread;
    std::optional<Undo> undo;
    bool ready = false;

    // The input thread is the only producer. Track only whether the
    // intervening events were plain word keys and spaces, never their values.
    uint64_t advance(bool printable = false, bool delimiter = false) {
        const auto next = generation.load() + 1;
        if (delimiter) lastSpace = next;
        else if (!printable) lastBarrier = next;
        generation = next;
        return next;
    }

    Continuation continued(const Job& job) const {
        const auto sequence = generation.load();
        const auto count = sequence - job.generation;
        if (!count || count > 48 || stopping || lastBarrier.load() > job.generation ||
            focused(fixture ? fixture : GetForegroundWindow()) != job.focus) return {};
        return {int(count), sequence == lastSpace.load()};
    }

    bool valid(const Job& job) const {
        return generation.load() == job.generation && !stopping &&
               focused(fixture ? fixture : GetForegroundWindow()) == job.focus;
    }

    bool reserveEdit(const Job& job) {
        std::lock_guard lock(mutex);
        if (stopping || generation.load() != job.generation) return false;
        // The second checkpoint is just before writing. Undo during an
        // asynchronous Select means restore the caret without typing.
        if (slot && slot->followsWrite && slot->generation == job.generation) return false;
        protectedJob = job;
        return true;
    }

    void finish(const Job& job, bool applied) {
        std::lock_guard lock(mutex);
        protectedJob.reset();
        if (!slot || !slot->followsWrite || slot->generation != job.generation) return;
        // The layout can change between pressing Undo and confirming the
        // forward edit. Follow only our own verified transition. The next
        // job must still match the active field, caret, text and layout.
        if (applied && undo && slot->focus.layout == job.focus.layout)
            slot->focus.layout = undo->focus.layout;
        SetEvent(changed);
    }

    bool waitForText(const Job& job, int milliseconds) {
        // A new keystroke wakes an outstanding read or retry. Idle typing
        // doesn't need to signal a kernel event on every key.
        waiting = true;
        if (job.generation != generation.load() || stopping) {
            waiting = false;
            return false;
        }
        LARGE_INTEGER delay;
        delay.QuadPart = -10000LL * milliseconds;
        bool elapsed;
        if (timer && SetWaitableTimer(timer, &delay, 0, nullptr, nullptr, FALSE)) {
            const HANDLE handles[]{changed, timer};
            elapsed = WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
        } else elapsed = WaitForSingleObject(changed, milliseconds) == WAIT_TIMEOUT;
        waiting = false;
        if (!elapsed) SetEvent(changed); // leave the new job available to the outer loop
        return elapsed && job.generation == generation.load() && !stopping;
    }

    std::optional<Edit> nativeEdit(const Job& job, const NativeField& field, const Edit* inverse) {
        const auto& ctx = job.focus;
        const bool automatic = job.action == Action::automatic;
        if (!field.supported()) return {};
        Selection initial;
        std::optional<Edit> edit;
        for (int attempt = 0; ; ++attempt) {
            if (!valid(job)) return {};
            const auto sel = field.selection();
            if (!sel) return {};
            initial = *sel;
            const auto [start, end] = initial;
            if (inverse) {
                if (start != end || end != inverse->end()) return {};
                edit = *inverse;
                break;
            }
            if (start != end && (automatic || end - start > 64)) return {};
            auto prefix = field.prefix(end);
            if (!prefix) return {};
            const std::wstring_view text = prefix->text;
            if (automatic && (text.empty() || (text.back() != L' ' && text.back() != 0xa0))) {
                if (attempt >= 4 || !waitForText(job, 1 << attempt)) return {};
                continue; // read-only retry, never retry a replacement
            }
            const auto selected = end - start;
            if (selected > text.size()) return {};
            edit = propose(selected ? text.substr(text.size() - selected) : text, end,
                           language(ctx.layout) == us, !automatic, selected || prefix->atBoundary, selected != 0);
            if (!edit || (selected && edit->start != start)) return {};
            break;
        }
        const DWORD stamp = inputTime();
        auto current = [&] {
            return valid(job) && (fixture || inputTime() == stamp);
        };
        if (!field.replace(*edit, initial, current, [&] { return reserveEdit(job); })) return {};
        return edit;
    }

    bool correct(const Job& job, BrowserEditor& browser) {
        auto previous = std::exchange(undo, {});
        hasUndo = false;
        const auto& ctx = job.focus;
        if (job.action == Action::prepare) {
            if (!ready || (!valid(job) && !continued(job))) return false;
            browser.prepare(ctx, job.web);
            return true;
        }
        const bool automatic = job.action == Action::automatic;
        const bool web = job.web != WebTarget::none;
        const auto budget = web ? (automatic ? 470ms : 500ms) : (automatic ? 40ms : 100ms);
        const auto deadline = job.started + budget;
        if (!ready || !valid(job) || Clock::now() >= deadline) return false;
        if (web && automatic) {
            // Read as soon as the renderer can publish the space. The editor
            // still waits for the physical key release before selecting.
            const auto time = std::chrono::ceil<std::chrono::milliseconds>(job.started + 10ms - Clock::now());
            if (time.count() > 0 && !waitForText(job, int(time.count()))) return false;
            if (!valid(job)) return false;
        }
        NativeField field(ctx.field, deadline);
        const bool reverting = job.action == Action::undo;
        if (reverting && (!previous || previous->generation + (job.followsWrite ? 0 : 1) != job.generation ||
                          previous->focus != ctx)) return false;
        HKL target = reverting ? previous->previous : other(ctx.layout);
        if (!target) return false;
        const Edit* inverse = reverting ? &previous->inverse : nullptr;
        auto edit = web
            ? browser.replace(ctx, job.web, job.action == Action::manual, inverse, deadline, job.typed,
                              [&] { return valid(job); }, [&](int ms) { return waitForText(job, ms); },
                              [&] { return continued(job); }, [&] { return reserveEdit(job); })
            : nativeEdit(job, field, inverse);
        if (!edit || !valid(job)) return false;
        // The layout request is synchronous on this worker only. Retain undo
        // even when an editor refuses to change language after a valid edit.
        if (target != ctx.layout)
            NativeField(ctx.field, Clock::now() + 32ms).send(WM_INPUTLANGCHANGEREQUEST, 0, LPARAM(target));
        Focus after = ctx;
        after.layout = GetKeyboardLayout(ctx.thread);
        if (generation.load() != job.generation ||
            focused(fixture ? fixture : GetForegroundWindow()) != after ||
            (after.layout != target && after.layout != ctx.layout)) return false;
        if (!reverting) {
            undo = Undo{after, edit->inverse(), ctx.layout, job.generation};
            hasUndo = true;
        } else if (auto word = history.record(*edit); !word.empty()) {
            std::lock_guard lock(mutex);
            suggestion = std::move(word);
            PostMessageW(owner, wordSuggested, 0, 0);
        }
        if (after.layout != target) PostMessageW(owner, layoutFailed, 0, 0);
        if (ctx.process == GetCurrentProcessId()) PostMessageW(ctx.window, WM_LADNO_LAYOUT, 0, 0);
        return true;
    }

    void run() {
        BrowserEditor browser;
        while (!stopping) {
            // Dispose UI Automation on the original COM thread after an idle
            // interval. With no client or undo record there are no wakeups.
            auto result = WaitForSingleObject(changed, (undo || browser.active()) ? 30000 : INFINITE);
            if (stopping || result == WAIT_FAILED) break;
            std::optional<Job> job;
            std::optional<VocabularyRequest> load;
            {
                std::lock_guard lock(mutex);
                job = std::exchange(slot, {});
                if (job && job->action == Action::undo) protectedJob = job;
                load = std::exchange(reload, {});
            }
            if (load) {
                const bool ok = loadVocabulary(personal, load->expanded, load->rules);
                if (ok) ready = true;
                PostMessageW(owner, dictionaryStatus, ok, ready);
            }
            if (job) {
                bool applied = correct(*job, browser);
                finish(*job, applied);
                if (fixture) PostMessageW(owner, testFinished, applied, LPARAM(job->id));
            }
            // A just-completed edit can already have an undo request waiting.
            // Let that job validate the previous generation before discarding it.
            if (undo && !job && (result == WAIT_TIMEOUT || undo->generation != generation.load())) {
                undo.reset();
                hasUndo = false;
            }
            if (!undo || (job && job->web == WebTarget::none)) browser.forget();
            if (result == WAIT_TIMEOUT && !job && browser.active()) {
                browser.disconnect();
                PostMessageW(owner, webIdle, 0, 0);
            }
        }
    }

public:
    explicit Worker(HWND window, fs::path file, HWND testWindow = nullptr)
        : owner(window), fixture(testWindow), personal(std::move(file)) {}
    Worker(const Worker&) = delete;
    ~Worker() {
        stopping = true;
        if (changed) SetEvent(changed);
        if (thread.joinable()) thread.join();
        if (timer) CloseHandle(timer);
        if (changed) CloseHandle(changed);
    }

    bool start(bool expanded, std::string rules = {}) {
        if (!changed) return false;
        thread = std::thread(&Worker::run, this);
        requestReload(expanded, std::move(rules));
        return true;
    }

    std::wstring takeSuggestion() {
        std::lock_guard lock(mutex);
        return std::exchange(suggestion, {});
    }

    void requestReload(bool expanded, std::string rules = {}) {
        typing = {};
        advance();
        {
            std::lock_guard lock(mutex);
            slot.reset();
            reload = VocabularyRequest{expanded, std::move(rules)};
        }
        SetEvent(changed);
    }

    void cancel(bool printable = false) {
        if (printable) typing.append();
        else typing = {};
        advance(printable);
        if (hasUndo.exchange(false) || waiting) SetEvent(changed);
    }

    uint64_t request(Action action, Focus focus, WebTarget web = WebTarget::none) {
        std::lock_guard lock(mutex);
        const auto current = generation.load();
        auto sameTarget = [&](const std::optional<Job>& other) {
            return other && other->generation == current && other->web == web &&
                   other->focus.window == focus.window && other->focus.field == focus.field &&
                   other->focus.thread == focus.thread && other->focus.process == focus.process;
        };
        bool followsWrite = false;
        if (action == Action::undo) {
            if (sameTarget(slot) && slot->action == Action::undo) return slot->id;
            if (sameTarget(protectedJob)) {
                if (protectedJob->action == Action::undo) return protectedJob->id;
                followsWrite = true;
            }
        }
        // Before the write, Undo simply cancels the proposed correction.
        // Once submitted, let the worker verify it before running Undo.
        // Ordinary typing or a focus change still invalidates both jobs.
        const auto id = ++nextId;
        const bool delimiter = action == Action::automatic && web != WebTarget::none && typing.length > 0;
        slot = Job{focus, action, followsWrite ? current : advance(false, delimiter), Clock::now(), web, id, followsWrite};
        if (action == Action::automatic && web != WebTarget::none)
            slot->typed = typing.finish(focus, slot->started);
        else if (action != Action::prepare)
            typing = {};
        if (!followsWrite) SetEvent(changed);
        return id;
    }
};
} // namespace ladno
