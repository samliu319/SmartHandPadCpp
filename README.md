# 智慧手寫板 C++17 原生版 (SmartHandPadCpp)

常駐 Windows 右下角系統匣的純原生 **C++17** 手寫輸入小工具，專為 **Windows 10 / 11 (x64)** 設計，完全**免安裝原廠驅動**、**無外部執行期相依**，可單檔攜帶執行。

## 架構與技術規格

- **程式語言與編譯工具**：C++17（使用 `llvm-mingw` UCRT `clang++` 靜態連結編譯，僅相依 **26 個** Windows 內建系統與 UCRT DLL）。
- **底層與系統整合**：原生 Win32 API（HID USB 免驅直讀、全域鍵鼠 Hook、`SetWinEventHook`、三層游標偵測、COM STA `msinkaut` 手寫辨識）。
- **GPU 全自繪 UI**：`Windows.UI.Composition` (DirectComposition) + `Direct3D 11` + `DXGI FLIP_DISCARD` + `Direct2D 1.1` + `DirectWrite` 全自繪透明玻璃卡片介面。

## 主要功能

- **免安裝原廠驅動直讀 USB HID**
  - 原生讀取 USB HID 手寫板，已實機驗證 `VID 08F2 / PID 6370` (`KingSon TouchPad`)，同時支援 Cypress (`04B4:FEF3`)、Elan (`1267:0701`) 及標準 Windows Digitizer (`UsagePage=0x0D`)，無手寫板時亦可用滑鼠測試書寫。
- **使用 Windows 內建繁體中文辨識引擎 + 自動補齊**
  - 優先使用 `Microsoft 中文(繁體)手寫辨識器`。若執行於未安裝該語言包的電腦，啟動檢查與 `Install_SmartHandPadCpp.bat` 皆支援一鍵自動以系統管理員權限透過官方 `dism` 下載安裝 `Language.Basic~~~zh-TW~0.0.1.0` 與 `Language.Handwriting~~~zh-TW~0.0.1.0`。
- **游標感知自動彈出**
  - 結合 Win32 `GetGUIThreadInfo`、MSAA `OBJID_CARET` 與 `IUIAutomation`（`TextPattern2` / `TextEditPattern` / `ValuePattern`）三層檢查，僅在可輸入文字游標處下筆時彈出於游標旁。
- **類新注音快速選字與相關字詞聯想**
  - 辨識完成立即送出首選字；辨識窗顯示期間可**連續**使用鍵盤 `1`～`9`（含右側數字鍵盤）或 `↑`/`↓`/`←`/`→` 切換替換候選字、`Enter` 確認、`Esc` 取消。
  - 內建常用繁中聯想詞庫與使用者自學紀錄（`%LocalAppData%\SmartHandPadCpp\user_phrases.txt`），搭配 `phrases_zh_tw.txt` 提供點選接續輸入。
- **智慧懸停與自動隱藏**
  - 滑鼠停留在辨識窗內會自動延長停留（至少 25 秒）；移開並點擊或切換其他視窗立即自動隱藏；移開未操作其他視窗則於閒置秒數後自動收起。
- **向量無損縮放（長輩大字體模式）**
  - 支援 **80%～220%** 即時向量縮放：可點視窗右上 `A-` / `A+`、拖曳右下角調整大小，或從系統匣右鍵「視窗大小」一鍵切換 `150%` / `175%` / `200%`。

## 使用方式

### 單檔攜帶執行
- 直接下載並雙擊 `SmartHandPadCpp.exe` 即可常駐系統匣使用（無需 .NET 或 VC++ Redistributable）；若將 `phrases_zh_tw.txt` 置於同資料夾可擴充聯想詞庫。

### 安裝與設定捷徑
- 執行 `Install_SmartHandPadCpp.bat` 可免系統管理員複製至 `%LocalAppData%\SmartHandPadCpp`、自動檢查繁中手寫辨識器、建立桌面／開始功能表捷徑並選擇是否開機自動啟動。

### 命令列參數
- `--minimized`：啟動後最小化常駐系統匣。
- `--check-zhtw`：檢查系統是否已安裝繁體中文手寫辨識器（已安裝回傳 `0`，缺少回傳 `2`）。
- `--selftest <logPath>`：執行 HID 解碼、COM 手寫辨識、詞庫查詢、鍵盤分類、DirectComposition 渲染與 1.5x 向量縮放自我測試。

## 自行編譯

需要 `llvm-mingw` UCRT（於 Windows 上執行）：

```powershell
.\build.ps1
```
