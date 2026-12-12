#ifndef NET_COMMON_PRESENTATIONMESSAGES_H
#define NET_COMMON_PRESENTATIONMESSAGES_H

#include <QMetaType>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

#include "core/selection/analysis_result.h"

namespace net {

// 中间站（站票）查询的通知载荷。
//
// 这里只放"查到了什么"：哪趟车、起讫站、各席别余票、要补/多买几站。
// 措辞（含界面用的 HTML 标记）由 app 层拼装——net 层不该决定用户看到的
// 长什么样，见 app/presentation/analysismessages.h。
struct MidStationNotice
{
    QString trainCode;
    QString fromStation;
    QString toStation;
    // 席别名 + 余票数（core::TicketCount::kPlenty 表示“有”，即充足）
    QVector<QPair<QString, int>> seats;
    QString midStation;
    // 正数 = 需要补的站数；负数 = 比到达站多买的站数
    int extraStations = 0;
};

// 展示层文案由 app 注入。
//
// 算法（core::analysis）只产出事实：选了哪趟车、哪个席别、余票多少、
// 为什么失败。要不要把这些事实说成"余票充足的车次优先提交"这样的句子，
// 是展示层的决定，所以这里放的是函数指针，由组合根（app/main.cpp）接上
// app 自己的措辞实现。
struct PresentationMessages
{
    // B10：中间站通知正文不再由 app 注入进 net；net 只把 MidStationNotice
    // 值对象发到界面，标题/图标/HTML 文案由 MainWindow 侧决定。
    // 候补分析结果 → 日志行
    std::function<QStringList(const core::analysis::CandidateResult &)> candidateMessages;
};

} // namespace net

Q_DECLARE_METATYPE(net::MidStationNotice)

#endif // NET_COMMON_PRESENTATIONMESSAGES_H
