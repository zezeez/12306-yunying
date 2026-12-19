#include "core/config/secret_codec.h"

#include <atomic>

namespace core
{

namespace
{

// R2-P2-13：安装/读取可能跨线程（配置提交 worker 与界面/网络线程），裸指针
// 并发读写是数据竞争。用 atomic 承载指针，安装与读取都是原子操作。
std::atomic<const SecretCodec *> g_secretCodec{nullptr};

} // namespace

void setSecretCodec(const SecretCodec *codec)
{
    g_secretCodec.store(codec, std::memory_order_release);
}

const SecretCodec *secretCodec()
{
    return g_secretCodec.load(std::memory_order_acquire);
}

} // namespace core
