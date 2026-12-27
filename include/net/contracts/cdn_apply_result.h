#ifndef NET_CONTRACTS_CDN_APPLY_RESULT_H
#define NET_CONTRACTS_CDN_APPLY_RESULT_H

#include <QString>
#include <QStringList>

namespace net {

// M-7：CDN 配置应用的真实终态。net 层只报告事实（状态、可用节点、失败原因），
// 展示措辞由 app 层组装——与 PresentationMessages 的分工一致。
//
// 终态语义：
//   Disabled     关闭请求已生效：代理已停、恢复直连（终态）
//   ParseError   配置文本非法：按既有契约视为禁用处理，代理已停（终态）
//   ProbeFailed  探测完成但没有可用节点：保持直连，缓存不写入（终态）
//   ProbePassed  探测通过、节点已提交本地代理：等子进程 READY 或失败收口（中间态）
//   Applied      子进程就绪握手（READY）确认，配置已生效（终态）
//   StartFailed  找不到助手/启动失败/就绪超时/子进程异常退出（终态）
struct CdnApplyResult
{
    enum class Status
    {
        Disabled,
        ParseError,
        ProbeFailed,
        ProbePassed,
        Applied,
        StartFailed,
    };

    Status status = Status::Disabled;
    // 探测通过 / 已应用节点；ParseError 时为空。
    QStringList addresses;
    // 事实性原因（解析错误文本、进程错误串等），成功时为空。
    QString detail;
};

} // namespace net

#endif // NET_CONTRACTS_CDN_APPLY_RESULT_H
