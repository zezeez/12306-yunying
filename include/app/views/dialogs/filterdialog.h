#ifndef APP_VIEWS_DIALOGS_FILTERDIALOG_H
#define APP_VIEWS_DIALOGS_FILTERDIALOG_H

#include <QDialog>
#include <QVector>

class ConfigData;
namespace core { class ConfigService; }

// 筛选条件对话框：从「一般设置」独立出来，由余票结果区标题行的
// 「查看•修改筛选」入口打开。更改即时生效并触发 filterChanged。
//
// 车型显隐是「筛选」语义，只有本对话框拥有它：
//   * 勾选框一律经 setTrainTypeVisible() 写入，不直接碰底层向量；
//   * 外部只能通过 visibleTrainTypes() 拿只读快照，不反向读控件状态。
class FilterDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FilterDialog(core::ConfigService &settings, const ConfigData *config,
                          QWidget *parent = nullptr);

    // 车次类型显隐以只读快照交给表格，控件状态不再被外部反向读取。
    QVector<bool> visibleTrainTypes() const;
    // 勾选框唯一的写入口：字头到显隐的映射只在这里维护一次。
    void setTrainTypeVisible(char code, bool visible);

signals:
    // 车型/时段/同城站筛选变更，主窗口据此重新过滤最近一次结果。
    void filterChanged();

private:
    core::ConfigService &m_settings;
    const ConfigData *m_config = nullptr;
    // 私有状态：外部只能看快照，不能直接改。
    QVector<bool> m_trainTypeShowVec;
};

#endif // APP_VIEWS_DIALOGS_FILTERDIALOG_H
