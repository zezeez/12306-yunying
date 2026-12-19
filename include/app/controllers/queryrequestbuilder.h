#ifndef APP_QUERY_REQUEST_BUILDER_H
#define APP_QUERY_REQUEST_BUILDER_H

#include <QtGlobal>

#include <cstdint>

// ConfigData 是全局命名空间的配置模型（见 core/config/configdata.h）。
class ConfigData;

namespace core {
struct SelectionContext;
namespace analysis {
struct AnalysisRequest;
}
} // namespace core

namespace app {

// A1：把「本轮查询要用什么配置与选择」的组装从 QWidget 里抽成纯函数。
// 所有输入都是值/常量引用，不读控件、不投递命令、不产生 UI 副作用，
// 可在纯逻辑测试里直接构造并断言。
//
// grabbing：是否处于真抢票（Pending 的手动查询按普通查询处理）。
// candidateSucceeded：候补是否已兑现，兑现后不再产出候补分析。
// requeryMidStation：本轮是否允许在分析未命中时补查经停站（一次性，消费后清零）。
core::analysis::AnalysisRequest buildQueryRequest(const ConfigData &config,
                                                  const core::SelectionContext &selection,
                                                  quint64 generation,
                                                  bool grabbing,
                                                  bool candidateSucceeded,
                                                  bool requeryMidStation);

} // namespace app

#endif // APP_QUERY_REQUEST_BUILDER_H
