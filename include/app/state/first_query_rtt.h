#ifndef APP_STATE_FIRST_QUERY_RTT_STORE_H
#define APP_STATE_FIRST_QUERY_RTT_STORE_H

namespace app {

// 定时抢票优化「首次查询 RTT」的独立样本窗口。
//
// 这份数据按服务器维度维护：样本来自当前直连或所选 CDN 节点的成功请求 RTT，
// 切换 CDN 节点 / 开关 CDN 时由持有方调用 clear() 清空，避免拿上一台服务器的
// 时延估算首查提前量。时延折线图是按时刻/时间段维度的展示数据，不随节点切换
// 清空；两者各管一份，互不引用。
//
// 用环形缓冲区保存最近 kCapacity 次成功采样；均值取 Hodges–Lehmann 估计量
// （所有两两均值 xi<=j 的中位数），崩溃点约 29%、正态效率约 95%，
// 对个别异常 RTT 的拉偏不敏感。
class FirstQueryRttStore
{
public:
    static constexpr int kCapacity = 32;

    // <=0 表示失败/取消样本，丢弃不入窗。
    void addSample(int milliseconds);
    void clear();
    // 滑动窗口内的 Hodges–Lehmann 估计值（ms），按当前样本实时计算；尚无样本返回 -1。
    int averageMs() const;
    int sampleCount() const { return m_count; }

private:
    int m_samples[kCapacity] = {};
    int m_next = 0;
    int m_count = 0;
};

} // namespace app

#endif // APP_STATE_FIRST_QUERY_RTT_STORE_H
