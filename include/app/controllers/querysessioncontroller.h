#ifndef APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H
#define APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H

#include <QObject>

#include <cstdint>

namespace app {

// 查询轮次的生命周期状态（评审 M3）：把「代次推进 / 单飞占位 / 终态身份判定」
// 这三个纯逻辑状态从 MainWindow 抽出来，让原本散在窗口里的查询时序可以单测。
//
// 它不认识任何 QWidget、presenter、状态面板、NetworkExecutor 或看门狗定时器：
// 只维护"当前是哪一轮、这一轮是否仍有效"。UI 展示与定时器仍由 MainWindow 持有，
// 但"迟到回包是否丢弃"的判断从此有单一、可测的归属地。
class QuerySessionController : public QObject
{
    Q_OBJECT

public:
    explicit QuerySessionController(QObject *parent = nullptr);

    // 界面先同步占位（IQueryService::tryBeginTicketQuery）再调用本方法推进代次。
    // 返回本轮 generation；0 表示未拿到名额、调用方不得发起。
    quint64 beginRound(bool claimSucceeded);

    // 看门狗到期：推进代次使迟到回包失效，返回新 generation。
    quint64 expireWatchdog();

    // 用户主动停止：推进代次，返回新 generation。
    quint64 stopRound();

    // 终态身份判定：只有当前轮的回包才被接受。
    bool accepts(quint64 generation) const { return generation != 0 && generation == m_generation; }

    quint64 generation() const { return m_generation; }
    bool roundActive() const { return m_roundActive; }

private:
    quint64 m_generation = 0;
    bool m_roundActive = false;
};

} // namespace app

#endif // APP_CONTROLLERS_QUERYSESSIONCONTROLLER_H
