#pragma once

namespace core::orderflow {

// 一次「候补跨日期余票查询」回包的业务判定。
//
// 12306 对某个候选日期没有候补车次时仍返回 status=true，只是 data.result 为空
// （data.map 也可能是空）。空结果是正常业务状态，不能当成失败：否则一条日期
// 没车就会把整轮候补打进失败终态，其他日期的查询也一起结束。
enum class DiffDateVerdict {
    ServerFailed, // status=false，服务端明确拒绝
    NoTrains,     // 该日期没有候补车次（正常）
    Malformed,    // 有车次却缺少车站映射，无法解析
    HasTrains     // 正常结果，可以进入分析
};

inline DiffDateVerdict judgeDiffDateReply(bool status, bool hasResultList, bool hasStationMap)
{
    if (!status) {
        return DiffDateVerdict::ServerFailed;
    }
    if (!hasResultList) {
        return DiffDateVerdict::NoTrains;
    }
    if (!hasStationMap) {
        return DiffDateVerdict::Malformed;
    }
    return DiffDateVerdict::HasTrains;
}

} // namespace core::orderflow
