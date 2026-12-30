#ifndef APP_SECRET_STORE_H
#define APP_SECRET_STORE_H

#include <QString>

#include <functional>

#include "core/config/secret_codec.h"

namespace core {
class LogBus;
}

namespace app {

// 本地秘密（12306 密码、邮箱授权码）的落盘编解码。
//
// 历史做法是把 `SM4_KEY_SECRET` 硬编码进二进制、用 SM4-ECB「加密」后写进 QSettings：
// 密钥随安装包分发给所有用户，等价于明文（docs/ARCHITECTURE.md 已承认这一点），
// 拿到配置文件的任何进程/备份都能解出密码。
//
// 现在秘密交给操作系统保管（见 app::SecretBackend）：
//   * Windows DPAPI   —— "dpapi:v2:" + base64(DPAPI(明文))
//   * macOS Keychain  —— "keychain:v1:" + base64(条目名)，明文在钥匙串里
//   * Linux libsecret —— "libsecret:v1:" + base64(条目名)，明文在 Secret Service 里
//
// 旧格式仍然读得出来，下次保存自动升级：
//   * "dpapi:v1:" + base64(DPAPI(SM4(明文)))
//   * 无前缀的纯 SM4 密文
//
// 找不到任何可用的平台后端时，protect() 失败——调用方（ConfigStore）据此拒绝
// 落盘。既不写明文，也不退回到内置密钥。
class SecretStore
{
public:
    // 把明文编码成可落盘的字符串。
    //
    // 成功时 Result.value 是带前缀的完整落盘串；空明文返回空串（表示"没有凭据"）。
    // 失败时 Result.ok 为 false，Result.error 说明原因（供界面提示）。
    static core::SecretCodec::Result protect(const QString &key, const QString &plain);

    // 还原明文。无法解密（换用户/换机器/数据损坏/别的平台保管）时返回失败。
    static core::SecretCodec::Result unprotect(const QString &key, const QString &stored);

    // R2-L8/F22：彻底删除系统凭据后端里该键的条目（取消记住密码/授权码时）。
    // 自包含后端（DPAPI）无独立条目，no-op 成功；Keychain/libsecret 真正删除。
    static core::SecretCodec::Result removeSecret(const QString &key);

    // 把实现装进 core::setSecretCodec()，让 core 的配置装载能解出明文。
    // 必须在任何 ConfigData::loadFromStore() 之前调用（main() 一开始就调）。
    //
    // logBus 用于把"没有保存成功/解不开"这类事件写进界面可见的日志通道。
    static void install(core::LogBus *logBus);

    // 当前用于写入的平台后端名（"dpapi" / "keychain" / "libsecret"）；
    // 没有可用后端时返回空串。
    static QString backendName();

    // 退出阶段在 commitNow() 之前调用：同步等待在途凭据任务结束，保证
    // busy 许可已归还、最终整份提交里的 secret 全部 writesToDisk=true。
    // 不经事件循环——a.exec() 返回后仍可靠；等待有上限，超时经 logBus 诊断。
    static void waitForPending(core::LogBus *logBus = nullptr);

    // N01/N81：是否存在在途凭据任务。退出提交 commitNow() 本身会为秘密键
    // 派生新的 protect/remove 任务；调用方据此在提交后再 drain，直到无新任务。
    static bool hasPendingTasks();

    // 真正异步的凭据操作入口：任务交给串行 SecretWorker，完成后把结果排回
    // 界面线程（若存在 QCoreApplication）执行回调；GUI 在等待期间不阻塞、
    // 可继续重绘，调用方自行禁用相关控件并校验配置版本。
    // 与同步 protect/unprotect/removeSecret（core::SecretCodec 契约，供启动装载
    // 与退出整份提交使用）并存，新界面代码应优先使用异步入口。
    static void protectAsync(const QString &key, const QString &plain,
                             std::function<void(const core::SecretCodec::Result &)> done);
    static void unprotectAsync(const QString &key, const QString &stored,
                               std::function<void(const core::SecretCodec::Result &)> done);
    static void removeAsync(const QString &key,
                            std::function<void(const core::SecretCodec::Result &)> done);

    // 退出阶段最后调用：停止并 join 串行工作线程，回收懒加载的 SecretWorker，
    // 不再让线程常驻到进程结束（测试进程也不会遗留线程）。
    static void shutdown();
};

} // namespace app

#endif // APP_SECRET_STORE_H
