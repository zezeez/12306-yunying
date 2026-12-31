#ifndef NET_META_TYPES_H
#define NET_META_TYPES_H

namespace net {

// 一次性注册跨线程排队信号用到的全部 Qt 元类型（qRegisterMetaType 幂等，重复调用无副作用）。
// 集中到这一处，任何入口（app main、NetworkStack、单测直接构造协议对象）都不会
// 因“恰好先构造了某个对象”才完成注册：缺注册时 Qt 只打一行 warning 并丢弃排队信号。
void registerNetMetaTypes();

} // namespace net

#endif // NET_META_TYPES_H
