#ifndef CORE_DOMAIN_EMAIL_ADDRESS_H
#define CORE_DOMAIN_EMAIL_ADDRESS_H

#include <QString>

namespace core
{

/**
 * @brief 发件人地址的分解结果。
 *
 * 界面上同一条信息有两种填法：简易模式只填本地部分、域名由下拉框提供；高级模式
 * 直接填完整地址。失效场景：把"本地部分 / 完整地址 / 拼接结果"三种写法混在同一个
 * 字段里，结果取决于"最后一次是哪个控件写的"（内存里是 foo@163.com、磁盘上是
 * foo，setValue 触发重载后内存又被改回 foo；反过来又会拼出 foo@163.com@163.com）。
 *
 * 现在统一成一种规范表示：完整地址 local@domain。界面上要显示本地部分时从这里拆。
 */
struct EmailAddressParts
{
    QString local;
    QString domain;    // /< 含 '@'，例如 "@163.com"；没有域名时为空

    bool hasDomain() const { return !domain.isEmpty(); }
};

/**
 * @brief 拆出本地部分与域名。
 *
 * 取第一个 '@' 之前为本地部分，之后到第二个 '@' 之前为域名，因此
 * "foo"、"foo@"、"foo@163.com"、"foo@163.com@163.com" 都能归一。
 */
EmailAddressParts splitEmailAddress(const QString &text);

/**
 * @brief 用本地部分 + 域名拼出完整地址；域名可带或不带 '@'。
 *
 * 本地部分里若混进了 '@'（例如误把完整地址传进来），只保留第一个 '@' 之前的部分。
 */
QString composeEmailAddress(const QString &local, const QString &domain);

/**
 * @brief 归一化为完整地址；没有任何 '@' 时返回本地部分本身。
 */
QString normalizeEmailAddress(const QString &text);

} // namespace core

#endif // CORE_DOMAIN_EMAIL_ADDRESS_H
