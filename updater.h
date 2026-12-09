#pragma once
#include <windows.h>
#include <string>

namespace shp {

constexpr UINT WM_SHP_UPDATE_CHECKED    = WM_APP + 32;
constexpr UINT WM_SHP_UPDATE_DOWNLOADED = WM_APP + 33;

struct UpdateCheckResult {
    bool ok = false;
    bool hasUpdate = false;
    bool manual = false;
    std::wstring latestTag;
    std::wstring downloadUrl;
    std::wstring htmlUrl;
    std::wstring errorMsg;
};

struct UpdateDownloadResult {
    bool ok = false;
    std::wstring stageDir;
    std::wstring errorMsg;
};

class Updater {
public:
    static int CompareVersions(const std::wstring& a, const std::wstring& b);
    static bool ParseReleaseJson(const std::string& json,
                                 std::wstring& outTag,
                                 std::wstring& outZipUrl,
                                 std::wstring& outHtmlUrl);

    static UpdateCheckResult CheckLatestSync(const std::wstring& currentVersion,
                                             const std::wstring& repo);

    static UpdateDownloadResult DownloadAndStageSync(const std::wstring& zipUrl);

    static bool CheckLatestAsync(HWND notifyHwnd,
                                 const std::wstring& currentVersion,
                                 const std::wstring& repo,
                                 bool manual);

    static bool DownloadAndStageAsync(HWND notifyHwnd, const std::wstring& zipUrl);

    static bool LaunchApplyUpdateAndPrepareExit(const std::wstring& stageDir,
                                                const std::wstring& exePath,
                                                DWORD currentPid,
                                                const std::wstring& relaunchArgs = L"");
};

} // namespace shp
