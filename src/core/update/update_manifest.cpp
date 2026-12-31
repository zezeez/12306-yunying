#include "core/update/update_manifest.h"
#include "version.h"

#include <QCryptographicHash>
#include <QFile>
#include <QUrl>

#include <limits>

namespace core::update {

namespace {

bool isHexDigest(const QString &digest)
{
    if (digest.size() != 64) {
        return false;
    }
    for (const QChar c : digest) {
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
                         || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
        if (!hex) {
            return false;
        }
    }
    return true;
}

bool isAsciiDigit(const QChar c)
{
    return c >= QLatin1Char('0') && c <= QLatin1Char('9');
}

} // namespace

bool isValidVersionString(const QString &version)
{
    if (version.isEmpty()) {
        return false;
    }

    // 允许 "1.2.3-rc4"：rc 后缀必须是 -rc + 至少一位数字，且只能出现一次。
    QString core = version;
    const int rcPos = version.indexOf(QLatin1String("-rc"));
    if (rcPos != -1) {
        if (version.indexOf(QLatin1String("-rc"), rcPos + 1) != -1) {
            return false;
        }
        core = version.left(rcPos);
        const QString rcNumber = version.mid(rcPos + 3);
        if (rcNumber.isEmpty()) {
            return false;
        }
        for (const QChar c : rcNumber) {
            if (!isAsciiDigit(c)) {
                return false;
            }
        }
    }

    if (core.isEmpty()) {
        return false;
    }

    // 点分数字：每段至少一位数字，不能空段，也不能含斜杠、反斜杠或空白。
    bool segmentHasDigit = false;
    for (const QChar c : core) {
        if (isAsciiDigit(c)) {
            segmentHasDigit = true;
            continue;
        }
        if (c == QLatin1Char('.')) {
            if (!segmentHasDigit) {
                return false;
            }
            segmentHasDigit = false;
            continue;
        }
        return false;
    }
    return segmentHasDigit;
}

namespace {

// 版本段取数字前缀，"3-beta" 这样的后缀不影响主版本比较。
int versionSegment(const QString &segment)
{
    int value = 0;
    for (const QChar c : segment) {
        if (c < QLatin1Char('0') || c > QLatin1Char('9')) {
            break;
        }
        value = value * 10 + (c.unicode() - '0');
    }
    return value;
}

// -rcN 的次级顺序：没有 rc 的正式版比任何 rc 都新；rc 序号越大越新。
// 正式版取 qint64 上界，rc 用序号本身（因此严格小于正式版）。
// 用 qint64 接住超长序号，解析失败按 0 处理——宁可判低，不把可疑版本
// 误判成"更新"从而绕过降级保护。调用方仍应先用 isValidVersionString 校验。
qint64 rcOrdinal(const QString &version)
{
    const int rcPos = version.indexOf(QLatin1String("-rc"));
    if (rcPos < 0) {
        return std::numeric_limits<qint64>::max();
    }
    bool ok = false;
    const qint64 number = version.mid(rcPos + 3).trimmed().toLongLong(&ok);
    return ok ? number : 0;
}

} // namespace

ManifestVerdict checkUpdateManifest(const QString &downloadUrl, const QString &sha256)
{
    const QString urlText = downloadUrl.trimmed();
    if (urlText.isEmpty()) {
        return ManifestVerdict::EmptyUrl;
    }
    const QUrl url(urlText);
    if (!url.isValid() || url.host().isEmpty()) {
        return ManifestVerdict::MalformedUrl;
    }
    // 主机固定为内置域名：不再从清单或配置里读"允许名单"，
    // 因为清单本身在验签前完全不可信。
    const QString host = url.host().toLower();
    if (host != QLatin1String(UPDATE_DOWNLOAD_HOST)) {
        return ManifestVerdict::UntrustedHost;
    }
    // 明文一律拒绝：没有"允许明文"的例外，也不需要配置开关。
    if (url.scheme().toLower() != QLatin1String("https")) {
        return ManifestVerdict::InsecureTransport;
    }
    const QString digest = sha256.trimmed().toLower();
    if (digest.isEmpty()) {
        return ManifestVerdict::MissingDigest;
    }
    if (!isHexDigest(digest)) {
        return ManifestVerdict::MalformedDigest;
    }
    return ManifestVerdict::Ok;
}

bool digestMatches(const QString &expectedSha256, const QByteArray &content)
{
    const QString expected = expectedSha256.trimmed().toLower();
    if (!isHexDigest(expected)) {
        return false;
    }
    const QByteArray digest =
        QCryptographicHash::hash(content, QCryptographicHash::Sha256).toHex();
    return digest.toLower() == expected.toLatin1();
}

bool digestMatchesFile(const QString &expectedSha256, const QString &filePath)
{
    const QString expected = expectedSha256.trimmed().toLower();
    if (!isHexDigest(expected)) {
        return false;
    }
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    // 流式：内存占用与包大小无关（旧的 readAll 路径是包大小的两倍）。
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return false;
    }
    return hash.result().toHex().toLower() == expected.toLatin1();
}

int compareVersions(const QString &left, const QString &right)
{
    const QStringList l = left.trimmed().split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const QStringList r = right.trimmed().split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const qsizetype count = qMax(l.size(), r.size());
    for (qsizetype i = 0; i < count; ++i) {
        const int lv = i < l.size() ? versionSegment(l.at(i)) : 0;
        const int rv = i < r.size() ? versionSegment(r.at(i)) : 0;
        if (lv != rv) {
            return lv < rv ? -1 : 1;
        }
    }
    // 主版本相同才轮到 rc。失效场景：在这里直接返回 0，
    // "0.4.0-rc9" 被当成 "0.4.0"，同号 RC 清单可绕过降级保护。
    const qint64 lrc = rcOrdinal(left);
    const qint64 rrc = rcOrdinal(right);
    if (lrc != rrc) {
        return lrc < rrc ? -1 : 1;
    }
    return 0;
}

bool isNewerVersion(const QString &candidate, const QString &current)
{
    return compareVersions(candidate, current) > 0;
}

} // namespace core::update
