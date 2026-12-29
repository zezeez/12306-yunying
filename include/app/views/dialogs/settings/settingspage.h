#ifndef APP_VIEWS_DIALOGS_SETTINGS_SETTINGSPAGE_H
#define APP_VIEWS_DIALOGS_SETTINGS_SETTINGSPAGE_H

#include <QObject>

#include "core/config/config_service.h"

class ConfigData;
class QTabWidget;

namespace app {

class NotificationService;

// 设置页的一个分区：把一类设置做成一个页签。
//
// 以前六个页签的构建函数全挤在 SettingDialog 一个类里（1300 多行、八十多个
// connect），改一个页签要在同一个文件里翻另外五个。现在每个分区自成一个类，
// 各自只管自己的控件与连线。
//
// 分区之间不互相持有、也不互相调用：需要跨分区的事由 SettingDialog 编排。
// 共享的只有两样，都由本基类持有：
//   * 一个 core::ConfigService —— 全设置页共用同一份，写入的唯一入口；
//   * 一个 ConfigData —— 已装载的配置模型，控件初值从这里读。
//
// 通知投递在服务里，不在对话框里；分区只在需要发测试消息时用它。
class SettingsPage : public QObject
{
    Q_OBJECT
public:
    explicit SettingsPage(core::ConfigService &settings, const ConfigData *config,
                          app::NotificationService *notifications = nullptr,
                          QObject *parent = nullptr);
    ~SettingsPage() override;

    // 把这一页的控件建出来并挂到页签上。
    virtual void build(QTabWidget *tab) = 0;

    // 通知服务的状态回执（邮件/微信）由各分区自己订阅。
    virtual void wireServiceEvents();
    // L7：关窗前提交尚未触发 editingFinished 的文本字段。
    virtual void commitPendingEdits() {}

protected:
    // 全设置页共用的那一个配置写入入口。分区不另建实例：
    // 同一个键被不同实例读写时容易读到旧值。
    core::ConfigService &m_settings;
    // 已装载的配置模型：控件初值从这里取，不再自己取单例。
    const ConfigData *m_config = nullptr;
    // 通知投递在服务里，不在对话框里；分区只在需要时用它发测试消息。
    app::NotificationService *m_notifications = nullptr;
};

} // namespace app

#endif // APP_VIEWS_DIALOGS_SETTINGS_SETTINGSPAGE_H
