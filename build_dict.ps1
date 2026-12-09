$ErrorActionPreference = 'Stop'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$outPath = Join-Path $dir 'phrases_zh_tw.txt'

Write-Output 'Downloading ldkrsi/jieba-zh_TW dict.txt (MIT License)...'
$wc = New-Object System.Net.WebClient
$wc.Encoding = [System.Text.Encoding]::UTF8
$rawDict = $wc.DownloadString('https://raw.githubusercontent.com/ldkrsi/jieba-zh_TW/master/jieba/dict.txt')

$code = @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

public static class DictCompiler {
    private static bool IsCjk(string s) {
        if (string.IsNullOrEmpty(s)) return false;
        for (int i = 0; i < s.Length; i++) {
            char c = s[i];
            if (c < 0x4E00 || c > 0x9FFF) return false;
        }
        return true;
    }

    struct Cand {
        public string Comp;
        public long Score;
    }

    public static string Build(string rawDict, string outPath) {
        string[] core = new string[] {
            "測:試,量,驗,評,定,速,溫,繪,算",
            "試:試,用,驗,看,題,卷,圖,點",
            "電:腦,話,視,影,子,池,動,郵,力,器,梯",
            "腦:袋,筋,力,中,部,波,海",
            "手:寫,機,動,續,術,套,錶,指,冊",
            "寫:字,作,好,法,實,信,下,入",
            "台:灣,北,中,南,東,積電",
            "臺:灣,北,中,南,東,語",
            "台灣:人,話,隊,銀,啤,風,高鐵,大",
            "臺灣:人,話,史,文,省",
            "電腦:版,桌,螢幕,展,教室,工程師",
            "天:氣,空,天,堂,亮,黑,才,使",
            "天氣:預報,真好,變冷,轉涼,不錯",
            "您:好,的,說,看,請,貴",
            "你:好,們,的,說,看,要,知,會",
            "我:們,的,想,要,會,在,是,也",
            "他:們,的,說,是,人,在",
            "她:們,的,說,是,人,在",
            "好:的,嗎,像,吃,看,用,多,處,棒",
            "不:是,要,會,行,知,過,錯,好,用,錯",
            "有:沒,點,些,人,時,用,關,效,空",
            "沒:有,關,事,辦,問,錯,人,空",
            "請:問,求,假,幫,示,客,進,坐",
            "謝:謝,意,禮,絕,忱",
            "謝謝:你,您,大家,幫忙,照顧",
            "早:安,上,起,餐,點,退,知道",
            "晚:安,上,餐,點,間,飯,睡",
            "午:安,餐,飯,休,後,間",
            "恭:喜,賀,敬,候",
            "恭喜:發財,恭喜,你,過關,獲獎",
            "開:始,發,機,門,心,啟,會,放",
            "關:於,係,閉,鍵,心,注,聯,機",
            "工:作,具,程,廠,業,資,夫",
            "使:用,者,命,得",
            "資:料,訊,源,格,金,產,深",
            "檔:案,名,期,案總管",
            "文:件,字,章,化,本,書,具",
            "字:體,型,幕,母,數,詞,典",
            "游:標,泳,戲,走,離",
            "遊:標,戲,玩,客,泳,樂",
            "辨:識,別,認,明",
            "問:題,候,號,卷,答",
            "今:天,年,日,晚,後",
            "明:天,白,確,顯,年,亮",
            "昨:天,晚,日,夜",
            "今早:安,見,出門",
            "明天:見,早上,下午,晚上,放假",
            "今天:好,早,中午,晚上,天氣,開心",
            "身:體,分,為,心,材,邊,障,高",
            "身體:健康,狀況,不適,檢查,很好",
            "祝:福,賀,好,壽,您",
            "生:活,日,氣,病,意,產,命,日快樂",
            "生日:快樂,蛋糕,禮物,派對",
            "銀:行,色,幕,牌,子",
            "微:軟,笑,信,波,妙,型",
            "搜:尋,集,查,羅",
            "網:路,頁,站,購,友,紅,球",
            "軟:體,硬體,件,弱,柿",
            "硬:體,碟,件,幣,朗",
            "鍵:盤,入,值,結"
        };

        var map = new Dictionary<string, Dictionary<string, long>>(60000);
        var coreKeys = new List<string>();

        Action<string, string, long> addEntry = (key, comp, score) => {
            if (string.IsNullOrEmpty(key) || string.IsNullOrEmpty(comp)) return;
            Dictionary<string, long> inner;
            if (!map.TryGetValue(key, out inner)) {
                inner = new Dictionary<string, long>();
                map[key] = inner;
            }
            long prev;
            if (!inner.TryGetValue(comp, out prev) || score > prev) {
                inner[comp] = score;
            }
        };

        // Seed curated daily Taiwanese entries with highest base priority
        foreach (string line in core) {
            int colon = line.IndexOf(':');
            if (colon <= 0) continue;
            string k = line.Substring(0, colon);
            string[] items = line.Substring(colon + 1).Split(',');
            coreKeys.Add(k);
            long weight = 2000000000L;
            foreach (string rawItem in items) {
                string it = rawItem.Trim();
                if (it.Length > 0) {
                    addEntry(k, it, weight);
                    weight -= 1000L;
                }
            }
        }

        // Parse jieba-zh_TW corpus
        var p1Freq = new Dictionary<string, long>();
        var p2Freq = new Dictionary<string, long>();
        var p3Freq = new Dictionary<string, long>();

        using (var sr = new StringReader(rawDict)) {
            string line;
            while ((line = sr.ReadLine()) != null) {
                if (line.Length == 0) continue;
                int sp1 = line.IndexOf(' ');
                if (sp1 <= 0) continue;
                string word = line.Substring(0, sp1).Trim();
                if (word.Length < 2 || word.Length > 4 || !IsCjk(word)) continue;

                int sp2 = line.IndexOf(' ', sp1 + 1);
                string freqStr = (sp2 > sp1) ? line.Substring(sp1 + 1, sp2 - sp1 - 1) : line.Substring(sp1 + 1);
                long freq;
                if (!long.TryParse(freqStr, out freq) || freq <= 0) continue;

                // 1-char prefix: length 2..3, min freq >= 2
                if ((word.Length == 2 || word.Length == 3) && freq >= 2) {
                    string k1 = word.Substring(0, 1);
                    string c1 = word.Substring(1);
                    long sc = (word.Length == 2) ? (freq * 3) : freq;
                    addEntry(k1, c1, sc);
                    long prevTot;
                    p1Freq[k1] = p1Freq.TryGetValue(k1, out prevTot) ? Math.Max(prevTot, freq) : freq;
                }
                // 2-char prefix: length 3..4, min freq >= 6
                if ((word.Length == 3 || word.Length == 4) && freq >= 6) {
                    string k2 = word.Substring(0, 2);
                    string c2 = word.Substring(2);
                    long sc = (word.Length == 3) ? (freq * 2) : freq;
                    addEntry(k2, c2, sc);
                    long prevTot;
                    p2Freq[k2] = p2Freq.TryGetValue(k2, out prevTot) ? Math.Max(prevTot, freq) : freq;
                }
                // 3-char prefix: length 4, min freq >= 12
                if (word.Length == 4 && freq >= 12) {
                    string k3 = word.Substring(0, 3);
                    string c3 = word.Substring(3);
                    addEntry(k3, c3, freq);
                    long prevTot;
                    p3Freq[k3] = p3Freq.TryGetValue(k3, out prevTot) ? Math.Max(prevTot, freq) : freq;
                }
            }
        }

        var selectedKeys = new List<string>();
        var seenKey = new HashSet<string>();

        foreach (string k in coreKeys) {
            if (seenKey.Add(k)) selectedKeys.Add(k);
        }

        Action<Dictionary<string, long>, int> addTopKeys = (freqMap, limit) => {
            var pairs = new List<KeyValuePair<string, long>>(freqMap);
            pairs.Sort((a, b) => b.Value.CompareTo(a.Value));
            int added = 0;
            foreach (var kv in pairs) {
                if (added >= limit) break;
                if (seenKey.Add(kv.Key)) {
                    selectedKeys.Add(kv.Key);
                    added++;
                }
            }
        };

        addTopKeys(p1Freq, 6500);
        addTopKeys(p2Freq, 24000);
        addTopKeys(p3Freq, 12000);

        var sb = new StringBuilder(1024 * 1024 * 2);
        sb.AppendLine("# 繁體中文相關字詞聯想詞庫 (UTF-8)");
        sb.AppendLine("# 語料基礎改編自 ldkrsi/jieba-zh_TW (MIT License)，並整合常用台灣日常詞頻與 1/2/3 字前綴聯想");

        int totalLines = 0;
        foreach (string k in selectedKeys) {
            Dictionary<string, long> inner;
            if (!map.TryGetValue(k, out inner) || inner.Count == 0) continue;
            var cands = new List<Cand>(inner.Count);
            foreach (var kv in inner) {
                cands.Add(new Cand { Comp = kv.Key, Score = kv.Value });
            }
            cands.Sort((a, b) => {
                int cmp = b.Score.CompareTo(a.Score);
                if (cmp != 0) return cmp;
                return a.Comp.Length.CompareTo(b.Comp.Length);
            });
            int maxItems = (k.Length == 1) ? 12 : (k.Length == 2 ? 8 : 5);
            int take = Math.Min(maxItems, cands.Count);
            sb.Append(k).Append(':');
            for (int i = 0; i < take; i++) {
                if (i > 0) sb.Append(',');
                sb.Append(cands[i].Comp);
            }
            sb.AppendLine();
            totalLines++;
        }

        File.WriteAllText(outPath, sb.ToString(), new UTF8Encoding(false));
        return string.Format("Generated {0} keys ({1} KB) at {2}", totalLines, new FileInfo(outPath).Length / 1024, outPath);
    }
}
'@

Add-Type -TypeDefinition $code -Language CSharp
$res = [DictCompiler]::Build($rawDict, $outPath)
Write-Output $res
