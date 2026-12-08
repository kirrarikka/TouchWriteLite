#include "recognizer.h"

#include <cstdio>
#include <combaseapi.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Input.Inking.h>

using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::UI::Input::Inking;

namespace {
void DebugLog(const wchar_t* text) {
    if (GetEnvironmentVariableW(L"TOUCHWRITE_DEBUG", nullptr, 0) == 0) return;
    wchar_t path[MAX_PATH]{};
    DWORD length = GetTempPathW(MAX_PATH, path);
    if (!length) return;
    std::wstring file = std::wstring(path, length) + L"TouchWriteLite-debug.log";
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, file.c_str(), L"a, ccs=UTF-8") == 0 && fp) {
        fwprintf(fp, L"%s\r\n", text);
        fclose(fp);
    }
}
constexpr double kCanvasWidth = 640.0;
constexpr double kCanvasHeight = 240.0;

std::wstring SelectChineseRecognizer(InkRecognizerContainer& container) {
    try {
        auto recognizers = container.GetRecognizers();
        for (const auto& recognizer : recognizers) {
            std::wstring name = recognizer.Name().c_str();
            if (name.find(L"Chinese") != std::wstring::npos ||
                name.find(L"\u4E2D\u6587") != std::wstring::npos ||
                name.find(L"\u7B80\u4F53") != std::wstring::npos ||
                name.find(L"\u7E41\u9AD4") != std::wstring::npos) {
                container.SetDefaultRecognizer(recognizer);
                return name;
            }
        }
    } catch (...) {
    }
    return L"\u7CFB\u7EDF\u9ED8\u8BA4\u624B\u5199\u8BC6\u522B\u5668";
}

void AppendUnique(std::vector<std::wstring>& target, const std::wstring& value) {
    if (value.empty()) return;
    if (std::find(target.begin(), target.end(), value) == target.end()) target.push_back(value);
}

CandidateResult RecognizeStrokes(InkRecognizerContainer& recognizerContainer, uint64_t generation,
                                 std::vector<Stroke> sourceStrokes) {
    CandidateResult output;
    output.candidates.reserve(9);
    output.generation = generation;
    try {
        InkStrokeBuilder builder;
        InkStrokeContainer strokes;
        for (const auto& source : sourceStrokes) {
            if (source.points.empty()) continue;
            std::vector<Point> pointList;
            pointList.reserve(source.points.size() + 1);
            for (const auto& p : source.points) {
                pointList.push_back(Point{static_cast<float>(p.x * kCanvasWidth), static_cast<float>(p.y * kCanvasHeight)});
            }
            if (pointList.size() == 1) pointList.push_back(pointList.front());
            auto points = winrt::single_threaded_vector<Point>(std::move(pointList));
            auto stroke = builder.CreateStroke(points);
            strokes.AddStroke(stroke);
        }
        if (strokes.GetStrokes().Size() == 0) {
            output.error = L"\u6CA1\u6709\u53EF\u8BC6\u522B\u7684\u7B14\u8FF9\u3002";
            return output;
        }

        auto results = recognizerContainer.RecognizeAsync(strokes, InkRecognitionTarget::All).get();
        for (const auto& result : results) {
            for (const auto& candidate : result.GetTextCandidates()) {
                AppendUnique(output.candidates, std::wstring(candidate.c_str()));
                if (output.candidates.size() >= 9) break;
            }
            if (output.candidates.size() >= 9) break;
        }
        if (output.candidates.empty()) {
            output.error = L"\u6CA1\u6709\u8BC6\u522B\u51FA\u6587\u5B57\uFF0C\u8BF7\u91CD\u5199\u3002";
        }
    } catch (const winrt::hresult_error& error) {
        output.error = L"\u8BC6\u522B\u5931\u8D25\uFF1A";
        output.error += error.message().c_str();
    } catch (const std::exception& error) {
        output.error = L"\u8BC6\u522B\u5931\u8D25\uFF1A";
        output.error += ToWide(error.what());
    } catch (...) {
        output.error = L"\u8BC6\u522B\u5931\u8D25\u3002";
    }
    return output;
}
}

Recognizer::~Recognizer() {
    Stop();
}

bool Recognizer::StartAsync(ResultCallback callback, std::wstring* error) {
    if (worker_.joinable()) return true;
    callback_ = std::move(callback);
    stopping_ = false;
    ready_ = false;
    busy_ = false;
    initError_.clear();
    try {
        worker_ = std::thread([this] { WorkerMain(); });
    } catch (const std::exception& exception) {
        initError_ = L"\u624B\u5199\u8BC6\u522B\u5668\u7EBF\u7A0B\u521B\u5EFA\u5931\u8D25\uFF1A";
        initError_ += ToWide(exception.what());
        if (error) *error = initError_;
        return false;
    }
    return true;
}

bool Recognizer::WaitReady(std::wstring* error) {
    std::unique_lock lock(mutex_);
    if (!readyCv_.wait_for(lock, std::chrono::seconds(8), [this] { return ready_ || !initError_.empty(); })) {
        if (error) *error = L"\u624B\u5199\u8BC6\u522B\u5668\u521D\u59CB\u5316\u8D85\u65F6\u3002";
        lock.unlock();
        Stop();
        return false;
    }
    if (!initError_.empty()) {
        if (error) *error = initError_;
        lock.unlock();
        Stop();
        return false;
    }
    return true;
}

bool Recognizer::Start(ResultCallback callback, std::wstring* error) {
    if (!worker_.joinable() && !StartAsync(std::move(callback), error)) return false;
    return WaitReady(error);
}
void Recognizer::Stop() {
    DebugLog(L"stop: begin");
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        pending_.reset();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        DebugLog(L"stop: joining");
        worker_.join();
        DebugLog(L"stop: joined");
        // Release unused WinRT/COM class factories so recognition support does not
        // keep idle modules, threads and handles resident after the panel is closed.
        CoFreeUnusedLibrariesEx(0, 0);
    }
    callback_ = nullptr;
    ready_ = false;
    busy_ = false;
    DebugLog(L"stop: done");
}

void Recognizer::Recognize(uint64_t generation, std::vector<Stroke> strokes) {
    {
        std::lock_guard lock(mutex_);
        pending_ = WorkItem{generation, std::move(strokes)};
    }
    cv_.notify_one();
}

bool Recognizer::Busy() const {
    std::lock_guard lock(mutex_);
    return busy_ || pending_.has_value();
}

void Recognizer::WorkerMain() {
    DebugLog(L"worker: begin");
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        DebugLog(L"worker: apartment ready");
        {
            InkRecognizerContainer container;
            DebugLog(L"worker: container created");
            name_ = SelectChineseRecognizer(container);
            DebugLog(L"worker: recognizer selected");
            {
                std::lock_guard lock(mutex_);
                ready_ = true;
            }
            readyCv_.notify_all();
            DebugLog(L"worker: ready");

            for (;;) {
                WorkItem item;
                {
                    std::unique_lock lock(mutex_);
                    cv_.wait(lock, [this] { return stopping_ || pending_.has_value(); });
                    if (stopping_) break;
                    item = std::move(*pending_);
                    pending_.reset();
                    busy_ = true;
                }

                DebugLog(L"worker: recognize begin");
                CandidateResult result = RecognizeStrokes(container, item.generation, std::move(item.strokes));
                DebugLog(L"worker: recognize end");
                {
                    std::lock_guard lock(mutex_);
                    busy_ = false;
                }
                if (callback_) {
                    try {
                        callback_(std::move(result));
                    } catch (...) {
                        DebugLog(L"worker: result callback failed");
                    }
                }
            }
            DebugLog(L"worker: releasing container");
        }
        DebugLog(L"worker: container released");
        // Drop C++/WinRT activation factories before the apartment is torn down; otherwise
        // the recognizer COM modules may stay loaded for the whole process lifetime.
        winrt::clear_factory_cache();
    } catch (const winrt::hresult_error& error) {
        {
            std::lock_guard lock(mutex_);
            initError_ = L"Windows \u624B\u5199\u8BC6\u522B\u5668\u4E0D\u53EF\u7528\uFF1A";
            initError_ += error.message().c_str();
            ready_ = true;
        }
        readyCv_.notify_all();
    } catch (const std::exception& error) {
        {
            std::lock_guard lock(mutex_);
            initError_ = L"\u624B\u5199\u8BC6\u522B\u5668\u521D\u59CB\u5316\u5931\u8D25\uFF1A";
            initError_ += ToWide(error.what());
            ready_ = true;
        }
        readyCv_.notify_all();
    } catch (...) {
        {
            std::lock_guard lock(mutex_);
            initError_ = L"\u624B\u5199\u8BC6\u522B\u5668\u521D\u59CB\u5316\u5931\u8D25\u3002";
            ready_ = true;
        }
        readyCv_.notify_all();
    }
    try {
        DebugLog(L"worker: uninit begin");
        winrt::uninit_apartment();
        DebugLog(L"worker: uninit end");
    } catch (...) {
    }
}