#ifndef APP_STATE_UPGRADESTATEMACHINE_H
#define APP_STATE_UPGRADESTATEMACHINE_H

namespace app {

// 更新流程的显式状态机。
//
// 过去 UpgradeManager 拿 QProgressDialog* 是否为空当作"进行中"的守卫，
// 于是出现了三类闭环缺口：失败路径只弹框不清理，对话框留着；取消只 abort
// 下载，已经排队的下载完成回调照样继续安装；一次失败后守卫永远为真，
// 用户必须重启才能再试。
//
// 现在状态与界面对象彻底分开：状态只表达"流程走到哪一步"，对话框只是
// 渲染。Cancelled / Failed 是显式终态，终态可以直接再次 beginDownload()，
// 不需要重启；每个异步回调在推进之前先检查当前状态。
enum class UpgradeState {
    Idle,         // 空闲，可以开始
    Downloading,  // 下载中
    Verifying,    // 校验中（清单地址/摘要/SHA-256）
    Installing,   // 解压与落地中（异步）
    Cancelled,    // 用户取消：终态
    Failed,       // 失败：终态
};

class UpgradeStateMachine
{
public:
    UpgradeState state() const { return m_state; }

    // 终态允许重试；忙碌状态不允许重入。
    bool canBeginDownload() const;
    bool beginDownload();
    bool beginVerifying();
    bool beginInstalling();
    bool cancel();
    bool fail();
    // 成功走到终点：回到 Idle（终态的清理由调用方另行负责）。
    bool finish();

    bool isBusy() const;
    bool isTerminal() const;
    bool isActive() const { return isBusy() || isTerminal(); }

private:
    UpgradeState m_state = UpgradeState::Idle;
};

} // namespace app

#endif // APP_STATE_UPGRADESTATEMACHINE_H
