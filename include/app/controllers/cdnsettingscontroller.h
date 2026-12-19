#ifndef APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H
#define APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H

#include <QObject>
#include <QStringList>

#include "core/flow/request_token.h"

#include <functional>

namespace core { class ConfigService; }

namespace app {

// CDN 设置编排（评审 11）：把散在 MainWindow 里的三段连接、三个回调注入、
// 跨线程 QPointer 双重判空与 invokeMethod 排队，全部收进本控制器。
//
// 它不认识任何 QWidget：探测结果通过 testFinished 信号发出，由窗口转发给
// 设置对话框（Qt 连接会在对话框析构时自动断开，因此不会悬空）。读配置与
// 三件网络侧动作都由组合根注入的窄回调完成，控制器只负责编排与生命周期。
class CdnSettingsController : public QObject
{
    Q_OBJECT

public:
    using ConfigApplier = std::function<void(bool, int, QString)>;
    using Tester = std::function<void(QString, std::function<void(QStringList, QStringList)>)>;
    using TestCanceller = std::function<void()>;

    explicit CdnSettingsController(core::ConfigService *config, QObject *parent = nullptr);
    ~CdnSettingsController() override;

    void setConfigApplier(ConfigApplier applier);
    void setTester(Tester tester);
    void setTestCanceller(TestCanceller canceller);

public slots:
    // 配置变更意图：读当前配置三键，交给 applier 投递到网络线程。
    void applyConfig();
    // 测试节点：只探测、不重启代理，结果排回本线程后经信号发出。
    void testNodes(const QString &ipText);
    // 取消在途探测（析构时也会调用）。
    void cancelTest();

signals:
    // 探测结束，已在界面线程；窗口把它转发给设置对话框。
    void testFinished(const QStringList &available, const QStringList &rejected);

private:
    core::ConfigService *m_config = nullptr;
    ConfigApplier m_configApplier;
    Tester m_tester;
    TestCanceller m_testCanceller;
    // R2-P3-03：测试代次。连续点"测试节点"时旧探测的迟到回包不得覆盖新一轮结果。
    core::flow::RoundToken m_test;
};

} // namespace app

#endif // APP_CONTROLLERS_CDNSETTINGSCONTROLLER_H
