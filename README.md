# 智慧手寫板 C++17 原生版 (SmartHandPadCpp)

常駐 Windows 右下角系統匣的純原生 **C++17** 手寫輸入小工具，專為 **Windows 10 / 11 (x64)** 設計，完全**免安裝原廠驅動**、**無外部執行期相依**，解壓縮即可雙擊使用。

## 下載與快速使用（免安裝）

1. 前往 [Releases 頁面](https://github.com/samliu319/SmartHandPadCpp/releases/latest) 下載單一壓縮檔 **`SmartHandPadCpp-v1.3.0-win64.zip`**（內含 `SmartHandPadCpp.exe` 與 `phrases_zh_tw.txt`）。
2. 解壓縮後雙擊 **`SmartHandPadCpp.exe`** 即常駐於右下角系統匣（完全無需 .NET 或 VC++ Runtime）。
3. 如需設定開機自動啟動，可直接在系統匣右鍵勾選「開機自動啟動」。

## 主要功能

- **支援繁體中文與簡體中文（含寫簡出繁／寫繁出簡）**
  - 預設使用 Windows 內建 `Microsoft 中文(繁體)手寫辨識器`；若尚未安裝「繁體中文」或「簡體中文」手寫辨識器，可直接在右下角右鍵 → **辨識語言** 一鍵透過 Windows 官方 DISM 自動下載安裝。
  - 右鍵 → **輸出繁簡轉換** 提供「原樣輸出」、「**一律轉為繁體中文 (寫簡出繁)**」、「**一律轉為簡體中文 (寫繁出簡)**」即時轉換（使用 Windows 原生 `LCMapStringEx`）。
- **高詞頻 1～3 字前綴聯想詞庫（約 3.1 萬筆）**
  - `phrases_zh_tw.txt` 基於開源台灣繁中詞頻語料 [ldkrsi/jieba-zh_TW](https://github.com/ldkrsi/jieba-zh_TW) (MIT License) 編譯整理，並結合日常常用台灣詞彙與 1／2／3 字滾動上下文比對（例如寫完「台灣」或「身體」自動提示後接詞），寫簡體字亦可雙向聯想，並自動記憶個人常用字詞至 `%LocalAppData%\SmartHandPadCpp\user_phrases.txt`。
- **系統匣版本顯示與 GitHub 一鍵自動更新**
  - 右鍵選單頂端與執行檔詳細資料皆顯示目前版本號，啟動後靜默檢查 GitHub 最新 Release 並於有新版時氣泡提示，點擊「發現新版本 — 點此立即更新」即可自動下載、驗證 ZIP、解壓覆寫並重新啟動。
- **強制 1×1 單字框辨識與天然比例書寫**
  - 使用 `InkRecognizerGuide` (`Rows=1, Columns=1`) 與 `1.15:1` 置中寫字框，避免「測」等合體字被拆成兩個字；支援右鍵調整「辨識等待時間」（`450ms`～`1200ms`）。
- **免安裝原廠驅動直讀 USB HID**
  - 原生讀取 USB HID 手寫板，已實機驗證 `VID 08F2 / PID 6370` (`KingSon TouchPad`)，同時支援 Cypress (`04B4:FEF3`)、Elan (`1267:0701`) 及標準 Windows Digitizer (`UsagePage=0x0D`)，無手寫板時亦可用滑鼠測試書寫。
- **游標感知自動彈出**
  - 結合 Win32 `GetGUIThreadInfo`、MSAA `OBJID_CARET` 與 `IUIAutomation` 三層檢查，僅在可輸入文字游標處下筆時彈出於游標旁。
- **類新注音快速選字**
  - 辨識完成立即送出首選字；辨識窗開啟期間可**連續**使用鍵盤 `1`～`9`（含右側數字鍵盤）或 `↑`/`↓`/`←`/`→` 切換替換候選字、`Enter` 確認、`Esc` 取消。
- **智慧懸停與自動隱藏**
  - 滑鼠停留在辨識窗內會自動延長停留（至少 25 秒）；點擊或切換其他視窗立即隱藏；滑鼠移開未操作他窗則於閒置秒數後自動收起。
- **向量無損縮放（長輩大字體模式）**
  - 支援 **80%～220%** 即時向量縮放：可點標題列 `A-` / `A+`、拖曳右下角調整大小，或從右鍵選單一鍵切換 `150%` / `175%` / `200%`。

## 架構與自行編譯

- **C++17 + `llvm-mingw` UCRT `clang++`**：靜態連結編譯，僅相依 **26 個** Windows 內建與 UCRT DLL。
- **GPU 全自繪介面**：DirectComposition + Direct3D 11 + DXGI `FLIP_DISCARD` + Direct2D 1.1 + DirectWrite。

```powershell
# 重新下載與編譯聯想詞庫 (選用)
.\build_dict.ps1

# 編譯 SmartHandPadCpp.exe
.\build.ps1
```

## 命令列參數

- `--minimized`：啟動後最小化常駐系統匣。
- `--check-zhtw`：檢查系統是否已安裝繁體中文手寫辨識器（已安裝回傳 `0`，缺少回傳 `2`）。
- `--selftest <logPath>`：執行 HID 解碼、COM 手寫辨識、詞庫載入與簡繁轉換、鍵盤分類、DirectComposition 渲染與 1.5x 向量縮放測試。
