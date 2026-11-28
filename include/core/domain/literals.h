#ifndef CORE_DOMAIN_LITERALS_H
#define CORE_DOMAIN_LITERALS_H

#include <QString>

// 全项目统一字符串字面量宏：`_("...")` 等价 `QStringLiteral("...")`。
// 历史上这个宏在 20 多个 .cpp 里各自重复定义，容易漏（漏了就 '_' was not declared）。
// 新代码与迁移中的文件统一 include 本头文件；已有本地定义的先保留，后续清理。
#ifndef _
#define _ QStringLiteral
#endif

#endif // CORE_DOMAIN_LITERALS_H
