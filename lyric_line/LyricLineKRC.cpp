//
// Created by LEGION on 2025/12/24.
//

#include "lyricline.hpp"
#include "lyricsyl.hpp"

QString LyricLine::toKRC() {
    QStringList text{};
    auto last = this->getInnerBegin();

    text.push_back(QString(R"([%1,%2])")
        .arg(static_cast<int64_t>(this->getInnerBegin()))
        .arg(static_cast<int64_t>(this->getLineDuration())));
    for (const auto &syl: this->_syl_s) {
        if (syl->isText()) {
            text.push_back(QString("<%1,0,0>%2")
                .arg(static_cast<int64_t>(last))
                .arg(syl->getText()));
        } else {
            text.push_back(syl->toKRC(this->getInnerBegin()));
            last = syl->getEnd();
        }
    }

    return text.join("");
}

QString LyricLine::getSubKRC(SubType role, const QString &lang) {
    QStringList text{};
    if (role == SubType::Translation) {
        if (this->_translation.contains(lang)) {
            const auto &ptr = this->_translation[lang];
            if (const auto sub_line = std::get_if<LyricLine>(ptr.get())) {
                text.push_back(QString(R"("%1")").arg(sub_line->toTXT()));
            } elif (const auto sub_pair = std::get_if<std::pair<QString, std::shared_ptr<QString>>>(ptr.get())) {
                text.push_back(QString(R"("%1")").arg(sub_pair->first));
            }
        } else {
            text.push_back(QString(R"("")"));
        }
    } else {
        // 音译：按主行音节逐个对齐，对不上的位置填空串
        const auto it = this->_transliteration.find(lang);
        if (it == this->_transliteration.end()) {
            text.push_back(QString(R"("")"));
        } elif (const auto sub_line = std::get_if<LyricLine>(it->second.get())) {
            for (const auto &orig_syl : this->_syl_s) {
                QString content{};
                for (const auto &syl : sub_line->_syl_s) {
                    if (const auto orig = syl->getOrig(); orig and orig == orig_syl) {
                        content = syl->getText();
                        break;
                    }
                }
                if (content.isEmpty()) {
                    // 没有 orig 链接的旧数据按起止时间兜底
                    for (const auto &syl : sub_line->_syl_s) {
                        if (syl->getBegin() == orig_syl->getBegin() and syl->getEnd() == orig_syl->getEnd()) {
                            content = syl->getText();
                            break;
                        }
                    }
                }
                text.push_back(QString(R"("%1")").arg(content));
            }
        } elif (const auto sub_pair = std::get_if<std::pair<QString, std::shared_ptr<QString>>>(it->second.get())) {
            text.push_back(QString(R"("%1")").arg(sub_pair->first));
        } else {
            text.push_back(QString(R"("")"));
        }
    }
    return text.join(",");
}
