#include "core/update/update_manifest.h"

#include <QCryptographicHash>
#include <QFile>
#include <QUrl>

namespace core::update {

namespace {

// 主机名大小写不敏感，比较前统一小写。
QStringList normalizedHosts(const QStringList &hosts)
{
    QStringList result;
    result.reserve(hosts.size());
    for (const QString &host : hosts) {
        const QString trimmed = host.trimmed().toLower();
        if (!trimmed.isEmpty()) {
            result.append(trimmed);
        }
    }
    return result;
}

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

} // namespace

ManifestVerdict checkUpdateManifest(const QString &downloadUrl, const QString &sha256,
                                    const QStringList &allowedHosts,
                                    const QStringList &insecureHosts)
{
    const QString urlText = downloadUrl.trimmed();
    if (urlText.isEmpty()) {
        return ManifestVerdict::EmptyUrl;
    }
    const QUrl url(urlText);
    if (!url.isValid() || url.host().isEmpty()) {
        return ManifestVerdict::MalformedUrl;
    }
    const QString host = url.host().toLower();
    if (!normalizedHosts(allowedHosts).contains(host)) {
        return ManifestVerdict::UntrustedHost;
    }
    const QString scheme = url.scheme().toLower();
    if (scheme != QLatin1String("https") && !normalizedHosts(insecureHosts).contains(host)) {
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
    return 0;
}

bool isNewerVersion(const QString &candidate, const QString &current)
{
    return compareVersions(candidate, current) > 0;
}

} // namespace core::update
