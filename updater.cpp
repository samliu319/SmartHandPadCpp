#include "updater.h"
#include "version.h"
#include <shellapi.h>
#include <winhttp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <thread>

namespace shp {

namespace {

std::atomic<bool> g_updateInFlight{false};

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &w[0], n);
    return w;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &s[0], n, nullptr, nullptr);
    return s;
}

std::array<int, 3> ParseVersionTriplet(const std::wstring& ver) {
    std::array<int, 3> parts{0, 0, 0};
    size_t i = 0;
    while (i < ver.size() && (ver[i] == L'v' || ver[i] == L'V' || ver[i] == L' ')) ++i;
    for (int idx = 0; idx < 3 && i < ver.size(); ++idx) {
        int val = 0;
        bool anyDigit = false;
        while (i < ver.size() && ver[i] >= L'0' && ver[i] <= L'9') {
            anyDigit = true;
            val = val * 10 + (ver[i] - L'0');
            ++i;
        }
        parts[idx] = val;
        if (!anyDigit) break;
        if (i < ver.size() && ver[i] == L'.') ++i;
        else break;
    }
    return parts;
}

bool ExtractJsonStringValue(const std::string& json, const std::string& key, size_t searchFrom,
                            std::string& outVal, size_t& outNextPos) {
    std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern, searchFrom);
    while (pos != std::string::npos) {
        size_t p = pos + pattern.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
        if (p < json.size() && json[p] == ':') {
            ++p;
            while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
            if (p < json.size() && json[p] == '"') {
                ++p;
                std::string val;
                bool esc = false;
                while (p < json.size()) {
                    char ch = json[p++];
                    if (esc) {
                        if (ch == 'n') val.push_back('\n');
                        else if (ch == 'r') val.push_back('\r');
                        else if (ch == 't') val.push_back('\t');
                        else val.push_back(ch);
                        esc = false;
                    } else if (ch == '\\') {
                        esc = true;
                    } else if (ch == '"') {
                        outVal = std::move(val);
                        outNextPos = p;
                        return true;
                    } else {
                        val.push_back(ch);
                    }
                }
            }
        }
        pos = json.find(pattern, pos + pattern.size());
    }
    return false;
}

bool WinHttpGet(const std::wstring& fullUrl,
                const wchar_t* extraHeaders,
                std::string* outBody,
                HANDLE outFile,
                uint64_t maxBytes,
                uint64_t& outBytesRead,
                std::wstring& outErr) {
    outBytesRead = 0;
    if (outBody) outBody->clear();

    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    wchar_t extra[512]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));

    if (!WinHttpCrackUrl(fullUrl.c_str(), static_cast<DWORD>(fullUrl.size()), 0, &uc)) {
        outErr = L"無效的網址";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"SmartHandPadCpp/1.3.0",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        hSession = WinHttpOpen(L"SmartHandPadCpp/1.3.0",
                               WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession) {
        outErr = L"無法初始化 WinHTTP 連線";
        return false;
    }

    DWORD protoBoth = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | 0x00002000; // TLS 1.2 + TLS 1.3 if supported
    if (!WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &protoBoth, sizeof(protoBoth))) {
        DWORD proto12 = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &proto12, sizeof(proto12));
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    WinHttpSetTimeouts(hSession, 10000, 10000, 10000, 30000);

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outErr = L"無法連線至 GitHub 伺服器";
        return false;
    }

    std::wstring reqPath = std::wstring(path) + extra;
    if (reqPath.empty()) reqPath = L"/";
    DWORD reqFlags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;

    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", reqPath.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = L"無法建立 HTTP 請求";
        return false;
    }

    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    BOOL ok = WinHttpSendRequest(hReq,
                                 extraHeaders ? extraHeaders : WINHTTP_NO_ADDITIONAL_HEADERS,
                                 extraHeaders ? static_cast<DWORD>(-1) : 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (ok) {
        ok = WinHttpReceiveResponse(hReq, nullptr);
    }
    if (!ok) {
        wchar_t errBuf[128]{};
        swprintf_s(errBuf, L"網路請求失敗 (WinHTTP %lu)", static_cast<unsigned long>(GetLastError()));
        outErr = errBuf;
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusCode = 0;
    DWORD statusSz = sizeof(statusCode);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSz, WINHTTP_NO_HEADER_INDEX);
    if (statusCode != 200) {
        wchar_t errBuf[128]{};
        swprintf_s(errBuf, L"GitHub 回傳狀態碼 %lu", static_cast<unsigned long>(statusCode));
        outErr = errBuf;
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    char buf[16384];
    DWORD avail = 0;
    bool readOk = true;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        while (avail > 0) {
            DWORD chunk = std::min<DWORD>(avail, static_cast<DWORD>(sizeof(buf)));
            DWORD got = 0;
            if (!WinHttpReadData(hReq, buf, chunk, &got)) {
                outErr = L"讀取下載資料失敗";
                readOk = false;
                break;
            }
            if (got == 0) break;
            outBytesRead += got;
            if (outBytesRead > maxBytes) {
                outErr = L"下載檔案大小超過限制";
                readOk = false;
                break;
            }
            if (outBody) {
                outBody->append(buf, got);
            }
            if (outFile != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                if (!WriteFile(outFile, buf, got, &written, nullptr) || written != got) {
                    outErr = L"寫入暫存檔案失敗";
                    readOk = false;
                    break;
                }
            }
            avail -= got;
        }
        if (!readOk) break;
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return readOk;
}

std::wstring GetTempUpdateRoot() {
    wchar_t tmp[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(tmp) : L".\\";
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
    return base + L"SmartHandPadCpp_Update";
}

void DeleteDirectoryTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring full = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                DeleteDirectoryTree(full);
            } else {
                SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(full.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

std::wstring EscapePsSingleQuotes(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 4);
    for (wchar_t ch : s) {
        if (ch == L'\'') out += L"''";
        else out.push_back(ch);
    }
    return out;
}

} // namespace

int Updater::CompareVersions(const std::wstring& a, const std::wstring& b) {
    auto pa = ParseVersionTriplet(a);
    auto pb = ParseVersionTriplet(b);
    for (int i = 0; i < 3; ++i) {
        if (pa[i] < pb[i]) return -1;
        if (pa[i] > pb[i]) return +1;
    }
    return 0;
}

bool Updater::ParseReleaseJson(const std::string& json,
                               std::wstring& outTag,
                               std::wstring& outZipUrl,
                               std::wstring& outHtmlUrl) {
    outTag.clear();
    outZipUrl.clear();
    outHtmlUrl.clear();

    std::string tagUtf8, htmlUtf8;
    size_t pos = 0;
    if (!ExtractJsonStringValue(json, "tag_name", 0, tagUtf8, pos) || tagUtf8.empty()) {
        return false;
    }

    size_t htmlPos = 0;
    std::string candHtml;
    while (ExtractJsonStringValue(json, "html_url", htmlPos, candHtml, htmlPos)) {
        if (candHtml.find("/releases/tag/") != std::string::npos) {
            htmlUtf8 = candHtml;
            break;
        }
        if (htmlUtf8.empty()) htmlUtf8 = candHtml;
    }

    size_t assetPos = 0;
    std::string candUrl;
    std::string fallbackUrl;
    while (ExtractJsonStringValue(json, "browser_download_url", assetPos, candUrl, assetPos)) {
        if (fallbackUrl.empty()) fallbackUrl = candUrl;
        if (candUrl.size() >= 4 &&
            (candUrl.compare(candUrl.size() - 4, 4, ".zip") == 0 ||
             candUrl.find(".zip?") != std::string::npos)) {
            outZipUrl = Utf8ToWide(candUrl);
            break;
        }
    }
    if (outZipUrl.empty() && !fallbackUrl.empty()) {
        outZipUrl = Utf8ToWide(fallbackUrl);
    }

    outTag = Utf8ToWide(tagUtf8);
    outHtmlUrl = Utf8ToWide(htmlUtf8);
    return !outTag.empty() && !outZipUrl.empty();
}

UpdateCheckResult Updater::CheckLatestSync(const std::wstring& currentVersion, const std::wstring& repo) {
    UpdateCheckResult res{};
    std::wstring apiUrl = L"https://api.github.com/repos/" + repo + L"/releases/latest";
    std::string json;
    uint64_t bytes = 0;
    std::wstring err;
    if (!WinHttpGet(apiUrl, L"Accept: application/vnd.github+json\r\n", &json, INVALID_HANDLE_VALUE, 2 * 1024 * 1024, bytes, err)) {
        res.ok = false;
        res.errorMsg = err;
        return res;
    }

    std::wstring tag, zipUrl, htmlUrl;
    if (!ParseReleaseJson(json, tag, zipUrl, htmlUrl)) {
        res.ok = false;
        res.errorMsg = L"無法解析 GitHub Release 版本資訊";
        return res;
    }

    res.ok = true;
    res.latestTag = tag;
    res.downloadUrl = zipUrl;
    res.htmlUrl = htmlUrl;
    res.hasUpdate = (CompareVersions(currentVersion, tag) < 0);
    return res;
}

bool Updater::CheckLatestAsync(HWND notifyHwnd,
                               const std::wstring& currentVersion,
                               const std::wstring& repo,
                               bool manual) {
    if (g_updateInFlight.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
    std::thread([notifyHwnd, currentVersion, repo, manual]() {
        auto* res = new UpdateCheckResult(CheckLatestSync(currentVersion, repo));
        res->manual = manual;
        g_updateInFlight.store(false, std::memory_order_release);
        if (!notifyHwnd || !IsWindow(notifyHwnd) ||
            !PostMessageW(notifyHwnd, WM_SHP_UPDATE_CHECKED, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    }).detach();
    return true;
}

UpdateDownloadResult Updater::DownloadAndStageSync(const std::wstring& zipUrl) {
    UpdateDownloadResult res{};
    std::wstring root = GetTempUpdateRoot();
    DeleteDirectoryTree(root);
    CreateDirectoryW(root.c_str(), nullptr);

    std::wstring zipPath = root + L"\\update.zip";
    std::wstring stageDir = root + L"\\stage";
    CreateDirectoryW(stageDir.c_str(), nullptr);

    HANDLE hFile = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        res.errorMsg = L"無法建立更新暫存壓縮檔";
        return res;
    }

    uint64_t dlBytes = 0;
    std::wstring err;
    bool dlOk = WinHttpGet(zipUrl, nullptr, nullptr, hFile, 64ULL * 1024 * 1024, dlBytes, err);
    CloseHandle(hFile);

    if (!dlOk || dlBytes < 65536) {
        res.errorMsg = err.empty() ? L"更新檔下載不完整" : err;
        return res;
    }

    // Verify ZIP PK\x03\x04 magic
    HANDLE hRead = CreateFileW(zipPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    uint8_t magic[4]{};
    DWORD rBytes = 0;
    if (hRead != INVALID_HANDLE_VALUE) {
        ReadFile(hRead, magic, 4, &rBytes, nullptr);
        CloseHandle(hRead);
    }
    if (rBytes != 4 || magic[0] != 0x50 || magic[1] != 0x4B || magic[2] != 0x03 || magic[3] != 0x04) {
        res.errorMsg = L"下載檔案不是有效的 ZIP 壓縮檔";
        return res;
    }

    // Extract using hidden PowerShell Expand-Archive
    std::wstring cmd = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command "
                       L"\"Expand-Archive -LiteralPath '" + EscapePsSingleQuotes(zipPath) +
                       L"' -DestinationPath '" + EscapePsSingleQuotes(stageDir) + L"' -Force\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    if (!CreateProcessW(nullptr, &mutableCmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        res.errorMsg = L"無法啟動解壓縮程式";
        return res;
    }

    WaitForSingleObject(pi.hProcess, 60000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::wstring stagedExe = stageDir + L"\\SmartHandPadCpp.exe";
    HANDLE hExe = CreateFileW(stagedExe.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    uint8_t mz[2]{};
    DWORD mzRead = 0;
    if (hExe != INVALID_HANDLE_VALUE) {
        ReadFile(hExe, mz, 2, &mzRead, nullptr);
        CloseHandle(hExe);
    }

    if (exitCode != 0 || mzRead != 2 || mz[0] != 'M' || mz[1] != 'Z') {
        res.errorMsg = L"解壓縮失敗或找不到新版 SmartHandPadCpp.exe";
    } else {
        res.ok = true;
        res.stageDir = stageDir;
    }
    return res;
}

bool Updater::DownloadAndStageAsync(HWND notifyHwnd, const std::wstring& zipUrl) {
    if (g_updateInFlight.exchange(true, std::memory_order_acq_rel)) {
        return false;
    }
    std::thread([notifyHwnd, zipUrl]() {
        auto* res = new UpdateDownloadResult(DownloadAndStageSync(zipUrl));
        g_updateInFlight.store(false, std::memory_order_release);
        if (!notifyHwnd || !IsWindow(notifyHwnd) ||
            !PostMessageW(notifyHwnd, WM_SHP_UPDATE_DOWNLOADED, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    }).detach();
    return true;
}

bool Updater::LaunchApplyUpdateAndPrepareExit(const std::wstring& stageDir,
                                              const std::wstring& exePath,
                                              DWORD currentPid,
                                              const std::wstring& relaunchArgs) {
    size_t slash = exePath.find_last_of(L"\\/");
    std::wstring exeDir = (slash == std::wstring::npos) ? L"." : exePath.substr(0, slash);
    std::wstring exeName = (slash == std::wstring::npos) ? exePath : exePath.substr(slash + 1);
    if (exeName.empty()) exeName = L"SmartHandPadCpp.exe";

    std::wstring root = GetTempUpdateRoot();
    std::wstring scriptPath = root + L"\\apply_update.ps1";

    std::wstring probePath = exeDir + L"\\.shp_write_probe";
    HANDLE hProbe = CreateFileW(probePath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    bool needAdmin = (hProbe == INVALID_HANDLE_VALUE);
    if (hProbe != INVALID_HANDLE_VALUE) {
        CloseHandle(hProbe);
    }

    std::wstring ps =
        L"$targetPid = " + std::to_wstring(currentPid) + L"\r\n"
        L"$stage = '" + EscapePsSingleQuotes(stageDir) + L"'\r\n"
        L"$dest = '" + EscapePsSingleQuotes(exeDir) + L"'\r\n"
        L"$exeName = '" + EscapePsSingleQuotes(exeName) + L"'\r\n"
        L"$relaunchArgs = '" + EscapePsSingleQuotes(relaunchArgs) + L"'\r\n"
        L"$deadline = (Get-Date).AddSeconds(20)\r\n"
        L"while ((Get-Date) -lt $deadline) {\r\n"
        L"    if (-not (Get-Process -Id $targetPid -ErrorAction SilentlyContinue)) { break }\r\n"
        L"    Start-Sleep -Milliseconds 200\r\n"
        L"}\r\n"
        L"Start-Sleep -Milliseconds 300\r\n"
        L"function Copy-WithRetry([string]$src, [string]$dst) {\r\n"
        L"    for ($i = 0; $i -lt 10; $i++) {\r\n"
        L"        try {\r\n"
        L"            Copy-Item -LiteralPath $src -Destination $dst -Force -ErrorAction Stop\r\n"
        L"            return $true\r\n"
        L"        } catch {\r\n"
        L"            Start-Sleep -Milliseconds 300\r\n"
        L"        }\r\n"
        L"    }\r\n"
        L"    return $false\r\n"
        L"}\r\n"
        L"$destExe = Join-Path $dest $exeName\r\n"
        L"$okExe = Copy-WithRetry (Join-Path $stage 'SmartHandPadCpp.exe') $destExe\r\n"
        L"$dict = Join-Path $stage 'phrases_zh_tw.txt'\r\n"
        L"if (Test-Path -LiteralPath $dict) {\r\n"
        L"    $null = Copy-WithRetry $dict (Join-Path $dest 'phrases_zh_tw.txt')\r\n"
        L"}\r\n"
        L"if ($okExe -and (Test-Path -LiteralPath $destExe)) {\r\n"
        L"    if ($relaunchArgs) {\r\n"
        L"        $p = Start-Process -FilePath $destExe -WorkingDirectory $dest -ArgumentList $relaunchArgs -Wait -PassThru\r\n"
        L"        Set-Content -LiteralPath (Join-Path $dest 'update_applied.ok') -Value ('exit=' + $p.ExitCode) -Encoding UTF8\r\n"
        L"    } else {\r\n"
        L"        Start-Process -FilePath $destExe -WorkingDirectory $dest\r\n"
        L"    }\r\n"
        L"}\r\n"
        L"Remove-Item -LiteralPath (Split-Path -Parent $stage) -Recurse -Force -ErrorAction SilentlyContinue\r\n";

    std::string utf8 = "\xEF\xBB\xBF" + WideToUtf8(ps);
    HANDLE hScript = CreateFileW(scriptPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hScript == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL wrOk = WriteFile(hScript, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(hScript);
    if (!wrOk || written != utf8.size()) return false;

    std::wstring params = L"-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + scriptPath + L"\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.lpVerb = needAdmin ? L"runas" : nullptr;
    sei.lpFile = L"powershell.exe";
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    return ShellExecuteExW(&sei) != FALSE;
}

} // namespace shp
