#pragma once
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace shp {

constexpr UINT WM_SHP_RECOG_DONE = WM_APP + 12;

struct InkPoint {
    float x = 0.0f;
    float y = 0.0f;
};

struct RecogResultPayload {
    int generation = 0;
    std::vector<std::wstring> candidates;
    std::wstring errorMsg;
};

class InkRecognizer {
public:
    InkRecognizer() = default;
    ~InkRecognizer();

    InkRecognizer(const InkRecognizer&) = delete;
    InkRecognizer& operator=(const InkRecognizer&) = delete;

    bool Start(HWND notifyHwnd);
    void Stop();

    std::vector<std::wstring> GetRecognizerNames() const;
    std::wstring ActiveRecognizerName() const;
    bool HasTraditionalChinese() const;
    bool HasSimplifiedChinese() const;
    bool SetRecognizer(const std::wstring& name);
    bool Reload();

    void RequestRecognize(int generation, const std::vector<std::vector<InkPoint>>& strokes);
    std::vector<std::wstring> RecognizeSync(const std::vector<std::vector<InkPoint>>& strokes, int maxCandidates, std::wstring& outError);

private:
    struct PendingJob {
        int generation = 0;
        std::vector<std::vector<InkPoint>> strokes;
        bool hasWork = false;
    };

    HWND _notifyHwnd = nullptr;
    std::thread _worker;
    std::atomic<bool> _stop{false};
    bool _ready = false;
    bool _initOk = false;

    mutable std::mutex _mtx;
    std::condition_variable _cv;
    PendingJob _pending;

    std::vector<std::wstring> _recognizerNames;
    std::wstring _activeName;
    std::wstring _requestedName;
    bool _switchRequested = false;

    void* _recsDisp = nullptr;
    void* _activeRecDisp = nullptr;

    void WorkerLoop();
    bool InitComOnWorker();
    void ShutdownComOnWorker();
    bool SelectRecognizerByNameOnWorker(const std::wstring& targetName);
    std::vector<std::wstring> DoRecognizeOnWorker(const std::vector<std::vector<InkPoint>>& strokes, int maxCandidates, std::wstring& outError);
};

} // namespace shp
