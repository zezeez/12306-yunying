#include "core/domain/station_directory.h"

#include <cstdint>

StationCodeResolution resolveStationCode(const StationDirectory &dir, const QString &name)
{
    // 目录靠网络异步到达；空目录时 codeByName 的"查不到"没有任何诊断价值，
    // 必须和"目录已加载但确实没这个站"区分开，否则启动期会把合法站名误报成错误。
    if (name.trimmed().isEmpty()) {
        return {StationCodeStatus::Empty, {}};
    }
    if (dir.isEmpty()) {
        return {StationCodeStatus::DirectoryNotReady, {}};
    }

    const QString code = dir.codeByName.value(name);
    if (code.isEmpty()) {
        return {StationCodeStatus::Missing, {}};
    }
    return {StationCodeStatus::Found, code};
}

namespace {
// 与线上文本的分段顺序一致：@站名|电报码|全拼|简拼@
enum StationFieldIndex : std::uint8_t {
    ETHREEPINYINCODE = 0,
    ESTANAME,
    ESTACODE,
    EFULLSTAPINYIN,
    ESIMPLESTAPINYIN,
    ESTACURRENTCOUNT,
};
} // namespace

StationDirectory parseStationDirectory(const QByteArray &nameText)
{
    StationDirectory dir;

    int i = 0;
    const int nameTextSize = static_cast<int>(nameText.size());

    while (i < nameTextSize && nameText[i] != '@')
    {
        ++i;
    }
    if (i == nameTextSize)
    {
        return dir;
    }
    ++i;

    QByteArray staName, staCode, staSimplePinYin, staFullPinYin;
    int sectionIndex = 0;

    for (; i < nameTextSize;) {
        int j = i + 1;
        while (j < nameTextSize && nameText[j] != '|' && nameText[j] != '@')
        {
            ++j;
        }

        if (j < nameTextSize) {
            if (j > i + 1) {
                switch (sectionIndex) {
                case ESTANAME:
                    staName = nameText.sliced(i + 1, j - (i + 1));
                    break;
                case ESTACODE:
                    staCode = nameText.sliced(i + 1, j - (i + 1));
                    break;
                case EFULLSTAPINYIN:
                    staFullPinYin = nameText.sliced(i + 1, j - (i + 1));
                    break;
                case ESIMPLESTAPINYIN:
                    staSimplePinYin = nameText.sliced(i + 1, j - (i + 1));
                    break;
                default:
                    break;
                }
            }
            sectionIndex++;
            if (nameText[j] == '@') {
                if (!staName.isEmpty() && !staCode.isEmpty() && !staFullPinYin.isEmpty() &&
                    !staSimplePinYin.isEmpty()) {
                    StationEntry entry;
                    entry.name = staName;
                    entry.code = staCode;
                    entry.fullPinYin = staFullPinYin;
                    entry.simplePinYin = staSimplePinYin;
                    dir.codeByName.insert(QString::fromUtf8(staName), QString::fromUtf8(staCode));
                    dir.entries.append(entry);
                }
                sectionIndex = 0;
                staName.clear();
                staCode.clear();
                staFullPinYin.clear();
                staSimplePinYin.clear();
            }
        }
        i = j;
    }

    // 文本末尾没有闭合的 '@' 时，最后一段仍可能是完整记录
    if (!staName.isEmpty() && !staCode.isEmpty() && !staFullPinYin.isEmpty() &&
        !staSimplePinYin.isEmpty()) {
        StationEntry entry;
        entry.name = staName;
        entry.code = staCode;
        entry.fullPinYin = staFullPinYin;
        entry.simplePinYin = staSimplePinYin;
        dir.codeByName.insert(QString::fromUtf8(staName), QString::fromUtf8(staCode));
        dir.entries.append(entry);
    }

    return dir;
}
