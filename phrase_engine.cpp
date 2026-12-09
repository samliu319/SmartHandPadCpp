#include "phrase_engine.h"
#include <windows.h>
#include <fstream>
#include <sstream>

namespace shp {

namespace {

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

std::wstring Trim(const std::wstring& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

void AddUnique(std::vector<std::wstring>& dst, const std::wstring& val, int maxCount) {
    if (val.empty() || static_cast<int>(dst.size()) >= maxCount) return;
    for (const auto& item : dst) {
        if (item == val) return;
    }
    dst.push_back(val);
}

} // namespace

void PhraseEngine::LoadBuiltins() {
    static const char* kFallback[] = {
        "測:試,量,驗,評,定,速,溫,繪",
        "試:試,用,驗,看,題,卷,圖,點",
        "電:腦,話,子,視,池,動,郵,力",
        "腦:袋,筋,力,中,部,波",
        "手:寫,機,動,續,術,套,錶,指",
        "寫:字,作,好,法,實,信,下,入",
        "系:統,列,數,結",
        "統:一,計,治,合,籌",
        "程:式,度,序,師",
        "式:樣,子,微,神",
        "安:裝,全,排,心,靜,定,慰",
        "裝:置,修,備,飾,載,進",
        "更:新,多,好,換,改,加",
        "新:的,年,聞,版,手,注音,竹,北",
        "你:好,們,的,說,看,要,知,會",
        "我:們,的,想,要,會,在,是,也",
        "他:們,的,說,是,人,在",
        "她:們,的,說,是,人,在",
        "好:的,嗎,像,吃,看,用,多,處",
        "是:否,的,不,啊,嗎,非",
        "不:是,要,會,行,知,過,錯,好",
        "在:哪,這,那,家,線,意,乎",
        "有:沒,點,些,人,時,用,關,效",
        "沒:有,關,事,辦,問,錯,人",
        "關:於,係,閉,鍵,心,注,聯",
        "這:個,裡,樣,些,次,邊,種,麼",
        "那:個,裡,樣,些,邊,麼,天",
        "什:麼,時",
        "麼:樣,事,人",
        "請:問,求,假,幫,示,客,進",
        "謝:謝,意,禮,絕",
        "今:天,年,日,晚,後",
        "明:天,白,確,顯,年,亮",
        "昨:天,晚,日,夜",
        "天:氣,空,天,堂,亮,黑,才,使",
        "台:灣,北,中,南,東,積電",
        "臺:灣,北,中,南,東,語",
        "灣:區,岸",
        "開:始,發,機,門,心,啟,會,放",
        "工:作,具,程,廠,業,資,夫",
        "作:業,品,家,用,為,法,者",
        "使:用,者,命,得",
        "用:戶,法,途,心,力,處",
        "資:料,訊,源,格,金,產,深",
        "訊:息,號,問",
        "檔:案,名,期",
        "文:件,字,章,化,本,書,具",
        "字:體,型,幕,母,數,詞,典",
        "詞:彙,語,典,句",
        "遊:標,戲,玩,客,泳,樂",
        "游:標,泳,戲,走,離",
        "標:題,準,點,記,誌,籤,示",
        "辨:識,別,認,明",
        "識:別,字,字率",
        "錯:誤,字,過,失,覺",
        "問:題,候,號,卷,答",
        "題:目,庫,材,外",
        "成:功,長,為,分,果,績,本,立",
        "功:能,效,課,力,勞",
        "能:夠,力,量,源,見",
        "可:以,能,惜,愛,怕,靠,見",
        "以:後,前,為,及,下,上,外,免",
        "大:家,小,學,約,概,量,陸,門",
        "小:時,心,孩,說,姐,學,吃,組",
        "中:文,國,華,間,心,央,午,等",
        "人:員,類,民,生,家,們,口,數",
        "時:間,候,代,期,刻,速,常",
        "間:隔,距,接,諜",
        "公:司,園,共,開,布,告,路,平",
        "司:機,法,令",
        "自:己,動,然,由,信,私,從",
        "動:作,畫,物,力,態,機",
        "應:該,用,對,付,變,答",
        "該:死,怎麼,有的",
        "發:現,展,生,送,表,明,言,出",
        "現:在,場,實,象,代,金",
        "經:過,驗,濟,常,理,營,典",
        "常:見,用,常,駐,態",
        "看:見,到,看,來,法,似,待,起來",
        "聽:說,見,到,講,力,話,從",
        "說:明,話,法,出,道,服",
        "想:要,法,像,起,念,到,必",
        "知:道,識,名,音,情,覺",
        "道:理,路,歉,德,具,別",
        "覺:得,悟,醒,察",
        "得:到,知,分,意,失",
        "到:底,達,處,期,來,了",
        "會:議,員,長,計,社,場",
        "回:覆,答,家,來,去,顧,報,收",
        "出:來,現,門,發,去,口,版,品",
        "進:行,入,步,度,階,展,口",
        "高:雄,興,度,等,級,峰,速,校",
        "精:準,彩,神,密,選,華,緻",
        "準:備,確,時,則,星",
        "確:定,實,認,保,切",
        "定:義,期,位,案,價,律",
        "設:定,計,備,置,施,立",
        "備:份,註,用,忘",
        "數:據,字,量,學,值,位",
        "網:路,頁,站,友,購,拍,絡",
        "路:線,口,徑,邊,燈,程",
        "線:上,路,索,條,性",
        "畫:面,圖,筆,家,布,質",
        "面:對,積,試,包,臨,前",
        "系:統,列,數",
        "快:速,樂,捷,點,遞",
        "速:度,率,記,成",
        "簡:單,易,介,體,訊,報",
        "繁:體,忙,雜,榮,殖",
        "便:利,宜,條,當",
        "利:用,益,潤,器,害",
        "方:法,式,便,向,案,面",
        "法:律,規,則,院,寶",
        "買:賣,東,到,單,家",
        "賣:家,場,出,點,力",
        "錢:包,幣,款,財",
        "早:安,上,餐,點,晨,期",
        "午:安,餐,飯,休,後",
        "晚:安,上,餐,飯,點,會",
        "吃:飯,飽,貨,虧,驚",
        "喝:水,茶,酒,咖啡",
        "睡:覺,眠,著,醒",
        "休:息,假,閒,養",
        "加:油,入,強,速,快,熱,班",
        "減:少,輕,肥,低,緩",
        "查:詢,找,看,驗,資料",
        "搜:尋,索,集,刮",
        "記:錄,得,住,憶,者,事本",
        "錄:音,影,取,製",
        "選:擇,項,單,取,手,舉",
        "點:擊,選,心,數,評,亮",
        "按:鈕,鍵,摩,照,時",
        "清:楚,潔,除,理,單,晨",
        "除:了,去,法,夕,非",
        "退:格,休,出,款,貨,步",
        "空:白,間,氣,調,中,地",
        "換:行,成,錢,句話,季"
    };

    for (const char* lineUtf8 : kFallback) {
        std::wstring line = Utf8ToWide(lineUtf8);
        size_t colon = line.find(L':');
        if (colon == std::wstring::npos || colon == 0) continue;
        std::wstring key = line.substr(0, colon);
        std::wstring rest = line.substr(colon + 1);
        std::vector<std::wstring>& vec = _baseMap[key];
        std::wstringstream ss(rest);
        std::wstring item;
        while (std::getline(ss, item, L',')) {
            item = Trim(item);
            if (!item.empty()) AddUnique(vec, item, 32);
        }
    }
}

void ParseTextIntoMap(const std::wstring& content,
                      std::unordered_map<std::wstring, std::vector<std::wstring>>& target,
                      bool prepend) {
    const wchar_t* p = content.data();
    size_t len = content.size();
    size_t i = 0;

    auto trimSlice = [&](size_t a, size_t b) -> std::wstring {
        while (a < b && (p[a] == L' ' || p[a] == L'\t' || p[a] == L'\r' || p[a] == L'\n')) ++a;
        while (b > a && (p[b - 1] == L' ' || p[b - 1] == L'\t' || p[b - 1] == L'\r' || p[b - 1] == L'\n')) --b;
        return (b > a) ? std::wstring(p + a, b - a) : std::wstring();
    };

    while (i < len) {
        size_t lineEnd = i;
        while (lineEnd < len && p[lineEnd] != L'\n') ++lineEnd;
        size_t nextLine = (lineEnd < len) ? (lineEnd + 1) : len;

        size_t s = i;
        size_t e = lineEnd;
        while (s < e && (p[s] == L' ' || p[s] == L'\t' || p[s] == L'\r')) ++s;
        while (e > s && (p[e - 1] == L' ' || p[e - 1] == L'\t' || p[e - 1] == L'\r')) --e;

        if (s < e && p[s] != L'#') {
            size_t colon = s;
            while (colon < e && p[colon] != L':') ++colon;
            if (colon > s && colon < e) {
                std::wstring key = trimSlice(s, colon);
                if (!key.empty()) {
                    std::vector<std::wstring>& vec = target[key];
                    size_t tokStart = colon + 1;
                    while (tokStart <= e) {
                        size_t comma = tokStart;
                        while (comma < e && p[comma] != L',') ++comma;
                        std::wstring item = trimSlice(tokStart, comma);
                        if (!item.empty()) {
                            if (prepend) {
                                bool found = false;
                                for (const auto& existing : vec) {
                                    if (existing == item) { found = true; break; }
                                }
                                if (!found) vec.insert(vec.begin(), item);
                            } else {
                                AddUnique(vec, item, 32);
                            }
                        }
                        if (comma >= e) break;
                        tokStart = comma + 1;
                    }
                }
            }
        }
        i = nextLine;
    }
}

void PhraseEngine::LoadFileInto(const std::wstring& path,
                                std::unordered_map<std::wstring, std::vector<std::wstring>>& target,
                                bool prepend) {
    if (path.empty()) return;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(h, nullptr);
    if (sz == INVALID_FILE_SIZE || sz == 0 || sz > 16 * 1024 * 1024) {
        CloseHandle(h);
        return;
    }
    std::string bytes(sz, '\0');
    DWORD readBytes = 0;
    BOOL ok = ReadFile(h, &bytes[0], sz, &readBytes, nullptr);
    CloseHandle(h);
    if (!ok || readBytes == 0) return;
    bytes.resize(readBytes);

    size_t start = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        start = 3;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data() + start, static_cast<int>(bytes.size() - start), nullptr, 0);
    if (n <= 0) return;
    std::wstring content(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data() + start, static_cast<int>(bytes.size() - start), &content[0], n);

    ParseTextIntoMap(content, target, prepend);
}

void PhraseEngine::Load(const std::wstring& dictPath, const std::wstring& userDictPath) {
    _baseMap.clear();
    _userMap.clear();
    _baseMap.reserve(45000);
    _userDictPath = userDictPath;
    LoadBuiltins();
    LoadFileInto(dictPath, _baseMap, false);
    LoadFileInto(userDictPath, _userMap, false);
}

std::wstring PhraseEngine::ConvertChineseScript(const std::wstring& input, bool toTraditional) {
    if (input.empty()) return L"";
    const wchar_t* locale = toTraditional ? L"zh-TW" : L"zh-CN";
    DWORD flags = toTraditional ? LCMAP_TRADITIONAL_CHINESE : LCMAP_SIMPLIFIED_CHINESE;
    int req = LCMapStringEx(locale, flags,
                            input.data(), static_cast<int>(input.size()),
                            nullptr, 0, nullptr, nullptr, 0);
    if (req <= 0) return input;
    std::wstring out(static_cast<size_t>(req), L'\0');
    int written = LCMapStringEx(locale, flags,
                                input.data(), static_cast<int>(input.size()),
                                &out[0], req, nullptr, nullptr, 0);
    if (written <= 0) return input;
    out.resize(static_cast<size_t>(written));
    return out;
}

std::vector<std::wstring> PhraseEngine::QueryRelated(const std::wstring& lastText, int maxCount) const {
    std::vector<std::wstring> res;
    if (lastText.empty() || maxCount <= 0) return res;

    auto appendFrom = [&](const std::unordered_map<std::wstring, std::vector<std::wstring>>& mp,
                          const std::wstring& key, bool convertBackToSimplified) {
        auto it = mp.find(key);
        if (it == mp.end()) return;
        for (const auto& w : it->second) {
            std::wstring item = convertBackToSimplified ? ConvertChineseScript(w, false) : w;
            AddUnique(res, item, maxCount);
            if (static_cast<int>(res.size()) >= maxCount) break;
        }
    };

    for (size_t suffixLen : {size_t{3}, size_t{2}, size_t{1}}) {
        if (lastText.size() >= suffixLen && static_cast<int>(res.size()) < maxCount) {
            std::wstring key = lastText.substr(lastText.size() - suffixLen);
            appendFrom(_userMap, key, false);
            if (static_cast<int>(res.size()) < maxCount) {
                appendFrom(_baseMap, key, false);
            }
        }
    }

    // Simplified Chinese fallback: map to Traditional, look up Taiwan lexicon, map back to Simplified
    if (static_cast<int>(res.size()) < maxCount) {
        std::wstring tradText = ConvertChineseScript(lastText, true);
        if (tradText != lastText) {
            for (size_t suffixLen : {size_t{3}, size_t{2}, size_t{1}}) {
                if (tradText.size() >= suffixLen && static_cast<int>(res.size()) < maxCount) {
                    std::wstring key = tradText.substr(tradText.size() - suffixLen);
                    appendFrom(_baseMap, key, true);
                }
            }
        }
    }

    return res;
}

void PhraseEngine::LearnAssociation(const std::wstring& prevText, const std::wstring& nextText) {
    if (prevText.empty() || nextText.empty()) return;
    std::wstring key = prevText.substr(prevText.size() - 1);
    std::vector<std::wstring>& vec = _userMap[key];
    for (size_t i = 0; i < vec.size(); ++i) {
        if (vec[i] == nextText) {
            vec.erase(vec.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }
    vec.insert(vec.begin(), nextText);
    if (vec.size() > 16) vec.resize(16);
    SaveUserDict();
}

void PhraseEngine::SaveUserDict() const {
    if (_userDictPath.empty()) return;
    size_t slash = _userDictPath.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        CreateDirectoryW(_userDictPath.substr(0, slash).c_str(), nullptr);
    }

    std::wstring out;
    for (const auto& kv : _userMap) {
        if (kv.second.empty()) continue;
        out += kv.first + L":";
        for (size_t i = 0; i < kv.second.size(); ++i) {
            if (i > 0) out += L",";
            out += kv.second[i];
        }
        out += L"\r\n";
    }
    std::string utf8 = WideToUtf8(out);
    HANDLE h = CreateFileW(_userDictPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        CloseHandle(h);
    }
}

} // namespace shp
