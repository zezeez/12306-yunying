#ifndef APP_SERVICES_QTI18N_H
#define APP_SERVICES_QTI18N_H

#include <QString>
#include <QStringList>

#include <memory>

class QApplication;
class QTranslator;

namespace core {
class LogBus;
}

namespace app {

// M31：Qt 自带简体中文翻译候选目录（按优先级去重）。
// 除 QLibraryInfo::paths(TranslationsPath) 外，显式包含 <程序目录>/translations
// 以及 macOS bundle 的 Contents/Resources/translations 与 Contents/Translations，
// 避免不同 Qt 版本 / 部署工具对 TranslationsPath 的映射差异导致静默加载不到。
QStringList qtTranslatorSearchDirs();

// 从候选目录（每个目录直接存放 .qm 文件）依次尝试加载 qtbase 简体中文翻译。
// 成功返回 QTranslator 所有权（父对象为空，由调用方决定安装/挂载位置），
// 并用 loadedFile 返回实际加载的文件路径；全部失败返回 nullptr。
std::unique_ptr<QTranslator> loadQtBaseTranslator(const QStringList &searchDirs,
                                                  QString *loadedFile = nullptr);

// 生产入口：加载 Qt 简体中文翻译并安装到 QApplication；成功与失败都写入 LogBus，
// 启动早期日志由 LogBus 缓冲，LogDock 订阅回放后用户可见，不再静默回落英文。
bool installQtChineseTranslator(QApplication &app, core::LogBus &logBus);

} // namespace app

#endif // APP_SERVICES_QTI18N_H
