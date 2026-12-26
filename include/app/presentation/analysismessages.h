#ifndef APP_PRESENTATION_ANALYSISMESSAGES_H
#define APP_PRESENTATION_ANALYSISMESSAGES_H

#include <QString>
#include <QStringList>

#include "core/selection/analysis_result.h"
#include "net/common/presentationmessages.h"

namespace app {

// 把分析结果翻译成界面文案。
//
// 措辞全部集中在这里：core::analysis 只产出事实（车次、余票、席别、失败原因、
// 一串 AnalysisEvent），"余票充足的车次优先提交"这类句子属于展示层。
// 过去这些句子写在 core/selection/analysis.cpp 里，改一个字要动算法层；
// 而且它们是通过 SelectionContext::log 回调混进算法的，让算法有了副作用。
QStringList analysisMessages(const core::analysis::AnalysisResult &result);

// 候补分析的文案。
QStringList candidateMessages(const core::analysis::CandidateResult &result);

// 中间站通知的正文（含界面用的 HTML 标记）。
QString midStationMessage(const net::MidStationNotice &notice);

// L67：把 paymentFinished 带来的 failureCategoryName() token（如 session-expired）
// 翻译成用户可读中文。原始 token 只写诊断日志，状态栏/Toast 只展示本映射结果。
QString paymentFailureUserText(const QString &categoryName);

} // namespace app

#endif // APP_PRESENTATION_ANALYSISMESSAGES_H
