//
// 从 LYS / QRC / YRC / KRC 文本反向解析为 LyricObject。
// 各格式的细节以对应 to*() 生成逻辑与 Lyricify 文档为准。
//

#include "LyricObject.hpp"
#include "LyricLine.hpp"
#include "LyricSyl.hpp"

#include <QDomDocument>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <limits>

// LyricObject 与 LyricLine 都声明了 friend struct LyricObjectParser，
// 这里可以直接读写它们的私有成员。
struct LyricObjectParser {
    using Status = lyric::utils::Status;
    using SubType = lyric::utils::SubType;
    using LyricTrans = lyric::utils::LyricTrans;

    static constexpr auto kLang = "zh-Hans";
    static constexpr auto kTransLang = "zh-Hans";
    static constexpr auto kRomaLang = "zh-Latn";

    struct RawSyl {
        QString text{};
        int64_t begin{};
        int64_t dur{};
        bool isText{};
    };

    struct HeadBody {
        QList<QPair<QString, QString>> headers{};
        QStringList body{};
    };

    // ---- 基础工具 ----

    static const QRegularExpression &headerRe() {
        static const QRegularExpression re(QStringLiteral(R"re(^\[([A-Za-z][A-Za-z0-9_-]*):(.*)\]$)re"));
        return re;
    }

    static const QRegularExpression &bodyRe() {
        static const QRegularExpression re(QStringLiteral(R"re(^\[(\d+),(\d+)\])re"));
        return re;
    }

    static QStringList splitLines(const QString &text) {
        auto t = text;
        if (not t.isEmpty() and t.front() == QChar(0xFEFF)) t.remove(0, 1);
        return t.split(QRegularExpression(QStringLiteral(R"re(\r\n|\n|\r)re")));
    }

    // 头部 [tag:value] 与正文 [数字,数字]… 分离；其余（空行、XML、YRC 的 JSON 说明行）丢弃
    static HeadBody splitHeadBody(const QString &text) {
        HeadBody out{};
        for (const auto &line : splitLines(text)) {
            if (bodyRe().match(line).hasMatch()) {
                out.body.push_back(line);
                continue;
            }
            const auto m = headerRe().match(line);
            if (m.hasMatch()) out.headers.push_back({m.captured(1), m.captured(2)});
        }
        return out;
    }

    static void addMeta(LyricObject &lyric, const QString &key, const QString &value) {
        for (const auto &meta : lyric._meta_data_s) {
            if (meta.key == key and meta.value == value) return;
        }
        lyric._meta_data_s.push_back({key, value});
    }

    static void applyHeaders(LyricObject &lyric, const QList<QPair<QString, QString>> &headers, const bool krc) {
        for (const auto &[tag, value] : headers) {
            if (tag == QStringLiteral("ti")) addMeta(lyric, QStringLiteral("musicName"), value);
            elif (tag == QStringLiteral("ar")) addMeta(lyric, QStringLiteral("artists"), value);
            elif (tag == QStringLiteral("al")) addMeta(lyric, QStringLiteral("album"), value);
            elif (tag == QStringLiteral("by")) {
                // KRC 的 [by] 来自 ttmlAuthorGithubLogin（见 toKRC）
                if (krc) addMeta(lyric, QStringLiteral("ttmlAuthorGithubLogin"), value);
                else addMeta(lyric, QStringLiteral("by"), value);
            }
        }
    }

    // ---- 音节解析 ----

    // QRC / LYS：text(start,dur)，从前往后匹配 `(数字,数字)`
    static QList<RawSyl> parseQrcSyls(const QString &s) {
        static const QRegularExpression re(QStringLiteral(R"re(\((\d+),(\d+)\))re"));
        QList<RawSyl> out{};
        qsizetype prev = 0;
        auto it = re.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            RawSyl raw;
            raw.text = s.mid(prev, m.capturedStart() - prev);
            raw.begin = m.captured(1).toLongLong();
            raw.dur = m.captured(2).toLongLong();
            raw.isText = raw.dur == 0;
            out.push_back(raw);
            prev = m.capturedEnd();
        }
        if (prev < s.size()) {
            RawSyl raw;
            raw.text = s.mid(prev);
            raw.isText = true;
            out.push_back(raw);
        }
        return out;
    }

    // YRC：(start,dur[,0])text 或 <start,0,0>text；KRC：<relOffset,dur,0>text（relative=true）
    static QList<RawSyl> parsePrefixSyls(const QString &s, const bool relative, const int64_t base) {
        static const QRegularExpression re(QStringLiteral(R"re(\((\d+),(\d+)(?:,\d+)?\)|<(\d+),(\d+),\d+>)re"));
        QList<QRegularExpressionMatch> ms{};
        auto it = re.globalMatch(s);
        while (it.hasNext()) ms.push_back(it.next());

        QList<RawSyl> out{};
        for (qsizetype i = 0; i < ms.size(); ++i) {
            const auto &m = ms[i];
            RawSyl raw;
            const auto t0 = m.capturedEnd();
            const auto t1 = (i + 1 < ms.size()) ? ms[i + 1].capturedStart() : s.size();
            raw.text = s.mid(t0, t1 - t0);
            if (not m.captured(1).isEmpty()) {
                raw.begin = m.captured(1).toLongLong();
                raw.dur = m.captured(2).toLongLong();
            } else {
                raw.begin = m.captured(3).toLongLong() + (relative ? base : 0);
                raw.dur = m.captured(4).toLongLong();
            }
            raw.isText = raw.dur == 0;
            out.push_back(raw);
        }
        return out;
    }

    // ---- 行装配 ----

    static void fixTextTimes(LyricLine &line) {
        const auto n = line._syl_s.size();
        if (n <= 1) return;
        for (qsizetype i = 0; i < n; ++i) {
            auto &syl = line._syl_s[i];
            if (not syl->getIsText()) continue;
            syl->setBegin(i > 0 ? line._syl_s[i - 1]->getEnd() : line._begin);
            syl->setEnd(i + 1 < n ? line._syl_s[i + 1]->getBegin() : line._end);
        }
    }

    static LyricLine buildLine(const QList<RawSyl> &raws, const int64_t lineBegin, const int64_t lineEnd) {
        LyricLine line;
        line._begin = LyricTime(lineBegin);
        line._end = LyricTime(lineEnd);
        for (const auto &raw : raws) {
            auto syl = std::make_shared<LyricSyl>();
            syl->setText(raw.text);
            if (raw.isText) {
                syl->setIsText(true);
            } else {
                syl->setBegin(LyricTime(raw.begin));
                syl->setEnd(LyricTime(raw.begin + raw.dur));
            }
            line._syl_s.push_back(syl);
        }
        if (line._syl_s.isEmpty()) {
            line._syl_s.push_back(std::make_shared<LyricSyl>(LyricSyl::fromText(QString())));
        }
        fixTextTimes(line);
        return line;
    }

    // ---- 背景人声（QRC 括号规则） ----

    static bool isOpenParen(const QChar c) {
        return c == QLatin1Char('(') or c == QChar(u'\uFF08');
    }

    static bool isCloseParen(const QChar c) {
        return c == QLatin1Char(')') or c == QChar(u'\uFF09');
    }

    static bool isParenWrapped(const LyricLine &line) {
        if (line._syl_s.isEmpty()) return false;
        auto first = line._syl_s.first()->getText();
        auto last = line._syl_s.last()->getText();
        while (not first.isEmpty() and first.front().isSpace()) first.remove(0, 1);
        while (not last.isEmpty() and last.back().isSpace()) last.chop(1);
        return not first.isEmpty() and not last.isEmpty() and isOpenParen(first.front()) and isCloseParen(last.back());
    }

    static void stripOuterParens(LyricLine &line) {
        if (line._syl_s.isEmpty()) return;

        auto &first_syl = line._syl_s.first();
        auto f = first_syl->getText();
        for (qsizetype i = 0; i < f.size(); ++i) {
            if (f[i].isSpace()) continue;
            if (isOpenParen(f[i])) f.remove(i, 1);
            break;
        }
        first_syl->setText(f);

        auto &last_syl = line._syl_s.last();
        auto l = last_syl->getText();
        for (qsizetype i = l.size() - 1; i >= 0; --i) {
            if (l[i].isSpace()) continue;
            if (isCloseParen(l[i])) l.remove(i, 1);
            break;
        }
        last_syl->setText(l);
    }

    // 把「括号包裹且前后行都不是」的行挂到上一行作 bg_line
    static QList<LyricLine> attachBgLines(QList<LyricLine> raw_lines) {
        QList<bool> like{};
        like.reserve(raw_lines.size());
        for (const auto &line : raw_lines) like.push_back(isParenWrapped(line));

        QList<LyricLine> lines{};
        for (qsizetype i = 0; i < raw_lines.size(); ++i) {
            const bool is_bg = like[i] and (i == 0 or not like[i - 1])
                               and (i + 1 == raw_lines.size() or not like[i + 1]);
            if (is_bg and not lines.isEmpty()) {
                auto bg = raw_lines[i];
                stripOuterParens(bg);
                bg._is_bg = true;
                lines.last()._bg_line = std::make_shared<LyricLine>(bg);
                continue;
            }
            lines.push_back(raw_lines[i]);
        }
        return lines;
    }

    // QRC 正文 → 行（含背景行挂载）
    static QList<LyricLine> parseQrcBody(const QStringList &bodyLines) {
        QList<LyricLine> raw_lines{};
        for (const auto &rawLine : bodyLines) {
            const auto m = bodyRe().match(rawLine);
            if (not m.hasMatch()) continue;
            const auto start = m.captured(1).toLongLong();
            const auto dur = m.captured(2).toLongLong();
            const auto raws = parseQrcSyls(rawLine.mid(m.capturedEnd()));
            raw_lines.push_back(buildLine(raws, start, start + dur));
        }
        return attachBgLines(raw_lines);
    }

    // ---- 副文件（翻译 / 音译） ----

    static bool isQrcStyle(const QString &text) {
        for (const auto &line : splitLines(text)) {
            if (bodyRe().match(line).hasMatch()) return true;
        }
        return false;
    }

    // LRC 风格：`[mm:ss.xxx]文本`
    static QList<QPair<int64_t, QString>> parseLrcSub(const QString &text) {
        static const QRegularExpression re(QStringLiteral(R"re(^\[([0-9:.]+)\](.*)$)re"));
        QList<QPair<int64_t, QString>> out{};
        for (const auto &line : splitLines(text)) {
            const auto m = re.match(line);
            if (not m.hasMatch()) continue;
            const auto [time, ok] = LyricTime::parse(m.captured(1));
            if (not ok) continue;
            out.push_back({static_cast<int64_t>(time), m.captured(2)});
        }
        return out;
    }

    static void storeSub(LyricObject &lyric, LyricLine &line, const bool isTrans, const bool isWord,
                         const QString &lang, const std::shared_ptr<LyricTrans> &ptr) {
        if (isTrans) {
            lyric._translation_s[{lang, isWord}][line.getKey()] = ptr;
            line.appendSubLine(SubType::Translation, lang, ptr);
        } else {
            lyric._transliteration_s[lang][line.getKey()] = ptr;
            line.appendSubLine(SubType::Transliteration, lang, ptr);
        }
    }

    // 背景行的翻译：放进主行翻译 pair 的第二项（TTML 会写成 x-bg span）
    static void attachBgText(LyricObject &lyric, LyricLine &line, const QString &text, const QString &lang,
                             const bool isTrans) {
        auto &line_map = isTrans ? line._translation : line._transliteration;
        std::pair<QString, std::shared_ptr<QString>> pair{};
        const auto it = line_map.find(lang);
        if (it != line_map.end()) {
            if (const auto p = std::get_if<std::pair<QString, std::shared_ptr<QString>>>(it->second.get())) pair = *p;
        }
        pair.second = std::make_shared<QString>(text);
        const auto ptr = std::make_shared<LyricTrans>(pair);
        storeSub(lyric, line, isTrans, false, lang, ptr);
    }

    static void attachLrcSub(LyricObject &lyric, QList<LyricLine> &lines, const QString &text, const QString &lang,
                             const bool isTrans) {
        const auto entries = parseLrcSub(text);
        for (const auto &[time, content] : entries) {
            if (content.isEmpty()) continue;

            bool done = false;
            for (auto &line : lines) {
                if (static_cast<int64_t>(line.getInnerBegin()) != time) continue;
                const auto ptr =
                    std::make_shared<LyricTrans>(std::pair<QString, std::shared_ptr<QString>>{content, {}});
                storeSub(lyric, line, isTrans, false, lang, ptr);
                done = true;
                break;
            }
            if (done) continue;

            for (auto &line : lines) {
                if (not line._bg_line) continue;
                if (static_cast<int64_t>(line._bg_line->getInnerBegin()) != time) continue;
                attachBgText(lyric, line, content, lang, isTrans);
                break;
            }
        }
    }

    // QRC 风格副文件：每行一个 LyricLine（逐字翻译 / 音译）
    static void attachQrcSub(LyricObject &lyric, QList<LyricLine> &lines, const QString &text, const QString &lang,
                             const bool isTrans) {
        const auto parsed = splitHeadBody(text);
        auto sub_lines = parseQrcBody(parsed.body);
        for (auto &sub : sub_lines) {
            const auto begin = static_cast<int64_t>(sub.getInnerBegin());
            for (auto &line : lines) {
                if (static_cast<int64_t>(line.getInnerBegin()) != begin) continue;
                sub.match(line);
                const auto ptr = std::make_shared<LyricTrans>(sub);
                storeSub(lyric, line, isTrans, true, lang, ptr);
                break;
            }
        }
    }

    // ---- 收尾 ----

    static void assignKeys(QList<LyricLine> &lines) {
        for (qsizetype i = 0; i < lines.size(); ++i) lines[i].setKey(QStringLiteral("L%1").arg(i + 1));
    }

    static void finalize(LyricObject &lyric, const QList<LyricLine> &lines) {
        lyric._line_s = lines;
        lyric._have_bg = false;
        for (const auto &line : lines) {
            if (line.getBgLine()) lyric._have_bg = true;
        }
        lyric._song_part_s.clear();
        lyric._song_part_s.push_back({static_cast<int>(lines.size()), QString()});
    }

    // ---- 四个格式 ----

    static std::pair<LyricObject, Status> parseQRC(const QString &src, const QString &trans, const QString &roma) {
        QString text = src;

        // XML 外壳：取 <Lyric_1 LyricContent="…"/>
        if (text.contains(QStringLiteral("LyricContent=")) or text.contains(QStringLiteral("<QrcInfos"))) {
            QDomDocument doc;
            if (not doc.setContent(text)) return {{}, Status::InvalidFormat};
            const auto nodes = doc.elementsByTagName(QStringLiteral("Lyric_1"));
            if (nodes.isEmpty()) return {{}, Status::InvalidStructure};
            text = nodes.at(0).toElement().attribute(QStringLiteral("LyricContent"));
        }

        const auto parsed = splitHeadBody(text);
        LyricObject lyric;
        lyric._lang = QString::fromLatin1(kLang);
        applyHeaders(lyric, parsed.headers, false);

        auto lines = parseQrcBody(parsed.body);
        if (lines.isEmpty()) return {{}, Status::InvalidStructure};
        assignKeys(lines);

        if (not trans.isEmpty()) {
            if (isQrcStyle(trans)) attachQrcSub(lyric, lines, trans, kTransLang, true);
            else attachLrcSub(lyric, lines, trans, kTransLang, true);
        }
        if (not roma.isEmpty()) {
            if (isQrcStyle(roma)) attachQrcSub(lyric, lines, roma, kRomaLang, false);
            else attachLrcSub(lyric, lines, roma, kRomaLang, false);
        }

        finalize(lyric, lines);
        return {lyric, Status::Success};
    }

    static std::pair<LyricObject, Status> parseLYS(const QString &src, const QString &trans) {
        static const QRegularExpression prop_re(QStringLiteral(R"re(^\[(\d+)\](.*)$)re"));

        // LYS 的正文行是 [property] 而不是 [数字,数字]，不能用 splitHeadBody
        HeadBody parsed{};
        for (const auto &line : splitLines(src)) {
            if (prop_re.match(line).hasMatch()) {
                parsed.body.push_back(line);
                continue;
            }
            const auto hm = headerRe().match(line);
            if (hm.hasMatch()) parsed.headers.push_back({hm.captured(1), hm.captured(2)});
        }

        LyricObject lyric;
        lyric._lang = QString::fromLatin1(kLang);
        applyHeaders(lyric, parsed.headers, false);

        QList<LyricLine> raw_lines{};
        QList<int> bgs{};   // 0 未设置 / 1 否 / 2 是
        QList<int> duets{}; // 0 未设置 / 1 左 / 2 右

        for (const auto &rawLine : parsed.body) {
            const auto m = prop_re.match(rawLine);
            if (not m.hasMatch()) continue;
            const auto property = m.captured(1).toInt();
            const auto raws = parseQrcSyls(m.captured(2));

            auto begin = std::numeric_limits<int64_t>::max();
            int64_t end = 0;
            for (const auto &raw : raws) {
                if (raw.isText) continue;
                begin = std::min(begin, raw.begin);
                end = std::max(end, raw.begin + raw.dur);
            }
            if (begin == std::numeric_limits<int64_t>::max()) begin = 0;

            raw_lines.push_back(buildLine(raws, begin, end));
            bgs.push_back(property / 3);
            duets.push_back(property % 3);
        }

        // 背景行挂载：属性 2 = 是；属性 0 = 未设置时按 QRC 括号规则
        QList<LyricLine> lines{};
        QList<int> line_duets{};
        for (qsizetype i = 0; i < raw_lines.size(); ++i) {
            bool is_bg = false;
            if (bgs[i] == 2) is_bg = true;
            elif (bgs[i] == 0) is_bg = isParenWrapped(raw_lines[i]);

            if (is_bg and not lines.isEmpty()) {
                auto bg = raw_lines[i];
                if (bgs[i] == 0) stripOuterParens(bg);
                bg._is_bg = true;
                lines.last()._bg_line = std::make_shared<LyricLine>(bg);
                continue;
            }
            lines.push_back(raw_lines[i]);
            line_duets.push_back(duets[i]);
        }

        // 对唱：1 = 左（v1，非 duet），2 = 右（v2，duet）
        bool have_duet = false;
        for (const auto d : line_duets) {
            if (d != 0) have_duet = true;
        }
        if (have_duet) {
            lyric._have_duet = true;
            lyric._agent_s.push_back(
                lyric::utils::Agent::create(lyric::utils::Agent::AgentType::Person, QStringLiteral("v1")));
            lyric._agent_s.push_back(
                lyric::utils::Agent::create(lyric::utils::Agent::AgentType::Person, QStringLiteral("v2")));
        }
        for (qsizetype i = 0; i < lines.size(); ++i) {
            const auto d = line_duets[i];
            if (d == 1) lines[i]._agent = QStringLiteral("v1");
            elif (d == 2) lines[i]._agent = QStringLiteral("v2");
            lines[i].setIsDuet(d == 2);
        }

        if (lines.isEmpty()) return {{}, Status::InvalidStructure};
        assignKeys(lines);
        if (not trans.isEmpty()) attachLrcSub(lyric, lines, trans, kTransLang, true);

        finalize(lyric, lines);
        return {lyric, Status::Success};
    }

    static std::pair<LyricObject, Status> parseYRC(const QString &src, const QString &trans) {
        const auto parsed = splitHeadBody(src);
        LyricObject lyric;
        lyric._lang = QString::fromLatin1(kLang);
        applyHeaders(lyric, parsed.headers, false);

        QList<LyricLine> raw_lines{};
        for (const auto &rawLine : parsed.body) {
            const auto m = bodyRe().match(rawLine);
            if (not m.hasMatch()) continue;
            const auto start = m.captured(1).toLongLong();
            const auto dur = m.captured(2).toLongLong();
            const auto raws = parsePrefixSyls(rawLine.mid(m.capturedEnd()), false, start);
            raw_lines.push_back(buildLine(raws, start, start + dur));
        }

        auto lines = attachBgLines(raw_lines);
        if (lines.isEmpty()) return {{}, Status::InvalidStructure};
        assignKeys(lines);
        if (not trans.isEmpty()) attachLrcSub(lyric, lines, trans, kTransLang, true);

        finalize(lyric, lines);
        return {lyric, Status::Success};
    }

    static std::pair<LyricObject, Status> parseKRC(const QString &src) {
        const auto parsed = splitHeadBody(src);
        LyricObject lyric;
        lyric._lang = QString::fromLatin1(kLang);
        applyHeaders(lyric, parsed.headers, true);

        QString language{};
        for (const auto &[tag, value] : parsed.headers) {
            if (tag == QStringLiteral("language")) {
                language = value;
                break;
            }
        }

        QList<LyricLine> lines{};
        for (const auto &rawLine : parsed.body) {
            const auto m = bodyRe().match(rawLine);
            if (not m.hasMatch()) continue;
            const auto start = m.captured(1).toLongLong();
            const auto dur = m.captured(2).toLongLong();
            const auto raws = parsePrefixSyls(rawLine.mid(m.capturedEnd()), true, start);
            lines.push_back(buildLine(raws, start, start + dur));
        }
        if (lines.isEmpty()) return {{}, Status::InvalidStructure};
        assignKeys(lines);

        // [language:base64]：{"content":[{"language":0,"lyricContent":[["…"]],"type":1}],"version":1}
        if (not language.isEmpty()) {
            const auto doc = QJsonDocument::fromJson(QByteArray::fromBase64(language.toLatin1()));
            if (doc.isObject()) {
                const auto content = doc.object().value(QStringLiteral("content")).toArray();
                for (const auto &block_value : content) {
                    const auto block = block_value.toObject();
                    const bool is_trans = block.value(QStringLiteral("type")).toInt() == 1;
                    const auto lyric_content = block.value(QStringLiteral("lyricContent")).toArray();

                    for (qsizetype i = 0; i < lyric_content.size() and i < lines.size(); ++i) {
                        const auto arr = lyric_content[i].toArray();
                        if (arr.isEmpty()) continue;

                        if (arr.size() == 1) {
                            const auto text = arr[0].toString();
                            if (text.isEmpty()) continue;
                            const auto ptr = std::make_shared<LyricTrans>(
                                std::pair<QString, std::shared_ptr<QString>>{text, {}});
                            storeSub(lyric, lines[i], is_trans, false,
                                     is_trans ? QString::fromLatin1(kTransLang) : QString::fromLatin1(kRomaLang), ptr);
                        } else {
                            LyricLine sub;
                            sub._begin = lines[i]._begin;
                            sub._end = lines[i]._end;
                            for (qsizetype j = 0; j < arr.size(); ++j) {
                                auto syl = std::make_shared<LyricSyl>();
                                syl->setText(arr[j].toString());
                                if (j < lines[i]._syl_s.size()) {
                                    syl->setBegin(lines[i]._syl_s[j]->getBegin());
                                    syl->setEnd(lines[i]._syl_s[j]->getEnd());
                                    syl->setIsText(lines[i]._syl_s[j]->isText());
                                } else {
                                    syl->setIsText(true);
                                }
                                sub._syl_s.push_back(syl);
                            }
                            sub.match(lines[i]);
                            const auto ptr = std::make_shared<LyricTrans>(sub);
                            storeSub(lyric, lines[i], is_trans, true,
                                     is_trans ? QString::fromLatin1(kTransLang) : QString::fromLatin1(kRomaLang), ptr);
                        }
                    }
                }
            }
        }

        finalize(lyric, lines);
        return {lyric, Status::Success};
    }
};

std::pair<LyricObject, LyricObject::Status> LyricObject::fromLYS(const QString &lys, const QString &trans) {
    return LyricObjectParser::parseLYS(lys, trans);
}

std::pair<LyricObject, LyricObject::Status> LyricObject::fromQRC(const QString &qrc, const QString &trans,
                                                                 const QString &roma) {
    return LyricObjectParser::parseQRC(qrc, trans, roma);
}

std::pair<LyricObject, LyricObject::Status> LyricObject::fromYRC(const QString &yrc, const QString &trans) {
    return LyricObjectParser::parseYRC(yrc, trans);
}

std::pair<LyricObject, LyricObject::Status> LyricObject::fromKRC(const QString &krc) {
    return LyricObjectParser::parseKRC(krc);
}
