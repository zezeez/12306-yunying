#ifndef APP_SERVICES_UPDATEROLLBACK_H
#define APP_SERVICES_UPDATEROLLBACK_H

#include <QString>

namespace app {

// 启动时的更新对账。
//
// 版本指针（.yunying_current）记录"当前应当运行哪个版本"，但指针本身不会
// 生效——必须有人读它。这里就是那个人：
//
//   * 平时：指针指向谁就是谁，指针与现实不一致时把指针修正过来；
//   * 上一次更新没走完（新版本起不来）：待确认标记还在，启动时按它回滚，
//     把版本指针退回上一版本——上一版本的目录一直保留着，随时能用。
//
// 这一层不碰任何控件：判定与写文件都是纯逻辑，能直接编进单元测试。
class UpdateRollback
{
public:
    struct Outcome {
        bool rolledBack = false;   // 是否真的退了回去
        QString pendingTarget;     // 上次没走完的更新指向哪个版本
        QString restoredVersion;   // 退回到哪个版本
        QString reason;            // 事实描述（措辞由界面层翻译）
    };

    // 启动时对账。
    //
    // currentVersionDir 是本次运行的版本目录名（程序所在目录的名字）。
    //   * 没有待确认标记：什么都没发生；
    //   * 标记指向的就是当前版本：本次启动正是那次更新，等它"确认可用"
    //     时（markHealthy）再删标记——现在删等于放弃观察；
    //   * 标记指向别的版本：上一次更新没有走完，把版本指针退回旧版本。
    static Outcome reconcileOnStartup(const QString &installRoot,
                                       const QString &currentVersionDir);

    // 走到"确认可用"时调用：本次更新到此才算真的走完，删掉待确认标记。
    // 标记指向的不是当前版本时不删——那是别人的更新，不是我们该清的。
    static bool markHealthy(const QString &installRoot, const QString &currentVersionDir);
};

} // namespace app

#endif // APP_SERVICES_UPDATEROLLBACK_H
