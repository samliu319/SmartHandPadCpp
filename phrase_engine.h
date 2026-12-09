#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace shp {

class PhraseEngine {
public:
    void Load(const std::wstring& dictPath, const std::wstring& userDictPath);
    std::vector<std::wstring> QueryRelated(const std::wstring& lastText, int maxCount = 8) const;
    void LearnAssociation(const std::wstring& prevText, const std::wstring& nextText);
    size_t EntryCount() const { return _baseMap.size(); }

    static std::wstring ConvertChineseScript(const std::wstring& input, bool toTraditional);

private:
    std::wstring _userDictPath;
    std::unordered_map<std::wstring, std::vector<std::wstring>> _baseMap;
    std::unordered_map<std::wstring, std::vector<std::wstring>> _userMap;

    void LoadBuiltins();
    void LoadFileInto(const std::wstring& path,
                      std::unordered_map<std::wstring, std::vector<std::wstring>>& target,
                      bool prepend);
    void SaveUserDict() const;
};

} // namespace shp
