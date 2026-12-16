//  LyricParser - A C++ library for parsing TTML and exporting to various lyric formats
//  Copyright (C) 2026  ranhengzhang
//
//  This library is free software; you can redistribute it and/or
//  modify it under the terms of the GNU Lesser General Public
//  License as published by the Free Software Foundation; either
//  version 3 of the License, or (at your option) any later version.
//
//  This library is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
//  Lesser General Public License for more details.
//
//  You should have received a copy of the GNU Lesser General Public
//  License along with this library.  If not, see <https://www.gnu.org/licenses/>.

#ifndef LYRIC_PARSER_LYRIC_H
#define LYRIC_PARSER_LYRIC_H

#include <variant>
#include <functional>

#include <QMap>
#include <QList>

#include "Agent.hpp"
#include "utils.hpp"

#include "LyricLine.hpp"

class LyricTime;

class LyricObject {
public:
    using Status = lyric::utils::Status;

    using SubType = lyric::utils::SubType;

    using LyricTrans = lyric::utils::LyricTrans;

    [[nodiscard]] static std::pair<LyricObject, Status> fromTTML(const QString &ttml);

    /**
     * @brief 从其它歌词格式解析（导出的逆向）
     * @param lys / qrc / yrc / krc 对应格式的文本（KRC 需先解密）
     * @param trans 可选的翻译副文件内容（LRC 或 QRC 风格，自动识别）
     * @param roma 可选的音译副文件内容
     */
    [[nodiscard]] static std::pair<LyricObject, Status> fromLYS(const QString &lys, const QString &trans = {});

    [[nodiscard]] static std::pair<LyricObject, Status> fromQRC(const QString &qrc, const QString &trans = {},
                                                                const QString &roma = {});

    [[nodiscard]] static std::pair<LyricObject, Status> fromYRC(const QString &yrc, const QString &trans = {});

    [[nodiscard]] static std::pair<LyricObject, Status> fromKRC(const QString &krc);

    /**
     * @brief 尝试用 TTML 里现成的简繁翻译与原文互换（繁简转换的优先路径）
     *
     * 找到目标文字（繁体 / 简体）的翻译后：
     *   - 逐字翻译（type="replacement"）：按时间戳逐个音节互换文本
     *   - 逐行翻译（type="subtitle"）：按字符顺序，非标点非空格的字符一一互换
     * 并把 <tt> 与 translation 的 xml:lang 互换。
     * @param to_traditional true = 简转繁（找繁体翻译），false = 繁转简（找简体翻译）
     * @param converter 可选：找不到对应翻译时，用它把原文按「整行」转成目标文字
     *        （保留词级上下文），再按音节切回，生成一份逐字翻译并执行同样的互换；
     *        由调用方注入 OpenCC 之类的转换函数，库本身不依赖它；为空则返回 false
     * @return 完成转换返回 true；既没有对应翻译又没有 converter 时返回 false
     */
    [[nodiscard]] bool convertByTranslation(bool to_traditional,
                                            const std::function<QString(const QString &)> &converter = {});

    [[nodiscard]] QString toTTML();

    [[nodiscard]] QString toAMLL();

    [[nodiscard]] QString toASS();

    [[nodiscard]] QString getLRCHead();

    /**
     * 转换为 LRC 歌词，以 Walkman 播放效果为准
     * @param extra 附加行类型 + 语言 @code "[x-trans/x-roman]:lang"</code> @endcode
     * @return @code [ orig_file, trans_file ] @endcode
     */
    [[nodiscard]] QString toLRC(const QString &extra);

    [[nodiscard]] QString getSubLRC(std::map<QString, std::shared_ptr<LyricTrans>> &map);

    [[nodiscard]] QString toSPL();

    /**
     * 转换为 QRC 歌词
     * @param ts_lang 翻译语言
     * @param roma_lang 音译语言
     * @return @code [ orig_file, trans_file, roma_file ] @endcode
     */
    [[nodiscard]] std::tuple<QString, QString, QString> toQRC(const QString &ts_lang, const QString &roma_lang);

    [[nodiscard]] QString getSubQRC(std::map<QString, std::shared_ptr<LyricTrans>> &map);

    /**
     * 转换为 LYS 歌词
     * @param lang 翻译语言
     * @return @code [ orig_file, trans_file ] @endcode
     */
    [[nodiscard]] std::pair<QString, QString> toLYS(const QString &lang);

    /**
     * 转换为 YRC 歌词
     * @param lang 翻译语言
     * @return @code [ orig_file, trans_file ] @endcode
     */
    [[nodiscard]] std::pair<QString, QString> toYRC(const QString &lang);

    [[nodiscard]] QString toKRC(const QString &ts_lang, const QString &roma_lang);

    [[nodiscard]] QString getSubKRC(SubType role, const QString &lang);

    [[nodiscard]] QString toTXT();

    [[nodiscard]] QMap<QString, QStringList> getMeta();

    [[nodiscard]] QMap<QString, QStringList> getPresetMeta();

    [[nodiscard]] QList<QPair<QString, QString>> getExtraMeta();

    [[nodiscard]] QStringList getSongWriter();

    /**
     * @brief 接收 Line 上报的附加行容器
     * @param role 类型
     * @param trans_map 附加行
     * @param line_key 行号
     */
    void appendSubLine(SubType role, const std::map<QString, std::shared_ptr<LyricTrans>>& trans_map, const QString& line_key);

    [[nodiscard]] QString getTitle(const QString &postfix = "");

    [[nodiscard]] QList<QString> getSubLangs() const;

    [[nodiscard]] QList<QString> getTransLangs() const;

    [[nodiscard]] QList<QString> getRomaLangs() const;

    [[nodiscard]] QString getLang() const;

    [[nodiscard]] LyricTime getDur();

    [[nodiscard]] LyricTime getStart();

    [[nodiscard]] bool haveDuet() const;

    [[nodiscard]] bool haveBg() const;

    [[nodiscard]] bool haveRoman() const;

    [[nodiscard]] bool haveTrans() const;

    void removeRuby();

private:
    friend struct LyricObjectParser;

    QString getAssHeader();

    struct LyricMeta {
        QString key{};
        QString value{};
        bool operator==(const LyricMeta&) const = default;
    };

    struct LyricPart {
        int count{};
        QString song_part{};
    };

    QString _lang{};

    QList<lyric::utils::Agent> _agent_s{};

    QStringList _song_writer_s{}; // 歌词作者

    QList<LyricMeta> _meta_data_s{}; // 元数据

    QList<LyricPart> _song_part_s{}; // 歌曲分段

    QList<LyricLine> _line_s{}; // 歌词行

    /**
     * @brief 翻译\n
     * @code { { lang:string, is_word:boolean }, list: { key:string, line:ref<LyricTrans> } } @endcode
     */
    QMap<std::pair<QString, bool>, std::map<QString, std::shared_ptr<LyricTrans>>> _translation_s{};

    /**
     * @brief 音译\n
     * @code { lang:string, list: { key:string, line:ref<LyricTrans> } } @endcode
     */
    QMap<QString, std::map<QString, std::shared_ptr<LyricTrans>>> _transliteration_s{};

    bool _have_duet{};

    bool _have_bg{};

    QString _leading_silence{};

    QString _lyric_offset{};
};

#endif //LYRIC_PARSER_LYRIC_H
