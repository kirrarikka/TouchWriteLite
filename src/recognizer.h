#pragma once

#include "common.h"

#include <condition_variable>
#include <deque>

class Recognizer {
public:
    using ResultCallback = std::function<void(CandidateResult)>;

    Recognizer() = default;
    ~Recognizer();

    Recognizer(const Recognizer&) = delete;
    Recognizer& operator=(const Recognizer&) = delete;

    bool Start(ResultCallback callback, std::wstring* error = nullptr);
    bool StartAsync(ResultCallback callback, std::wstring* error = nullptr);
    bool WaitReady(std::wstring* error = nullptr);
    bool Running() const { return worker_.joinable(); }
    void Stop();
    void Recognize(uint64_t generation, std::vector<Stroke> strokes);
    bool Busy() const;

    const std::wstring& Name() const { return name_; }

private:
    struct WorkItem {
        uint64_t generation{};
        std::vector<Stroke> strokes;
    };

    void WorkerMain();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable readyCv_;
    std::optional<WorkItem> pending_;
    std::thread worker_;
    ResultCallback callback_;
    std::wstring name_;
    std::wstring initError_;
    bool stopping_{};
    bool ready_{};
    bool busy_{};
};
