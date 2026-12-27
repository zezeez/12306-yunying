#include "app/services/qti18n.h"

#include "core/log/log_bus.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

namespace app {

namespace {
void appendUniqueDir(QStringList &dirs, const QString &rawPath)
{
    if (rawPath.isEmpty()) {
        return;
    }
    const QString clean = QDir::cleanPath(rawPath);
    if (!dirs.contains(clean, Qt::CaseInsensitive)) {
        dirs.append(clean);
    }
}
} // namespace

QStringList qtTranslatorSearchDirs()
{
    QStringList dirs;
    for (const QString &p : QLibraryInfo::paths(QLibraryInfo::TranslationsPath)) {
        appendUniqueDir(dirs, p);
    }
    // Windows 发布包：windeployqt 默认把 .qm 放在 <exe 目录>/translations。
    const QString appDir = QCoreApplication::applicationDirPath();
    appendUniqueDir(dirs, appDir + QStringLiteral("/translations"));
#if defined(Q_OS_DARWIN)
    // macOS .app：可执行文件在 Contents/MacOS，翻译可能在 Resources/translations
    // （Qt 6.12 现代布局）或 Contents/Translations。
    appendUniqueDir(dirs, appDir + QStringLiteral("/../Resources/translations"));
    appendUniqueDir(dirs, appDir + QStringLiteral("/../Translations"));
#endif
    return dirs;
}

std::unique_ptr<QTranslator> loadQtBaseTranslator(const QStringList &searchDirs,
                                                  QString *loadedFile)
{
    auto translator = std::make_unique<QTranslator>();
    const QLocale locale(QLocale::Chinese, QLocale::China);
    for (const QString &dir : searchDirs) {
        if (translator->load(locale, QStringLiteral("qtbase"), QStringLiteral("_"), dir)) {
            if (loadedFile != nullptr) {
                *loadedFile = QDir(dir).filePath(QStringLiteral("qtbase_zh_CN.qm"));
            }
            return translator;
        }
        // windeployqt（无 --translations 参数或给 zh_CN）只产出合并名 qt_zh_CN.qm，
        // 永远不会生成 qtbase_zh_CN.qm；内容与 qtbase 同源，作为兜底名再试一次。
        if (translator->load(locale, QStringLiteral("qt"), QStringLiteral("_"), dir)) {
            if (loadedFile != nullptr) {
                *loadedFile = QDir(dir).filePath(QStringLiteral("qt_zh_CN.qm"));
            }
            return translator;
        }
    }
    return nullptr;
}

bool installQtChineseTranslator(QApplication &app, core::LogBus &logBus)
{
    const QStringList dirs = qtTranslatorSearchDirs();
    QString loadedFile;
    std::unique_ptr<QTranslator> translator = loadQtBaseTranslator(dirs, &loadedFile);
    if (!translator) {
        logBus.post(QStringLiteral("Qt 简体中文翻译加载失败（qtbase_zh_CN.qm / qt_zh_CN.qm 均未找到），"
                                   "Qt 标准按钮可能显示英文；已搜索目录：%1")
                        .arg(dirs.join(QStringLiteral("; "))));
        return false;
    }
    translator->setParent(&app);
    app.installTranslator(translator.get());
    logBus.post(QStringLiteral("Qt 简体中文翻译已加载：%1").arg(loadedFile));
    translator.release();
    return true;
}

} // namespace app
