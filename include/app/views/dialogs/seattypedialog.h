#ifndef SEATTYPEDIALOG_H
#define SEATTYPEDIALOG_H

#include <QDialog>
#include <QMap>
#include <QListWidget>
#include <QPushButton>
#include "app/views/widgets/doublelistwidget.h"

class SelectionModel;
class ConfigData;
class QLabel;
class QShowEvent;
namespace core { class ConfigService; }

class SeatTypeDialog : public QDialog
{
    Q_OBJECT
public:
    SeatTypeDialog(SelectionModel *selection, const ConfigData *config,
                   core::ConfigService &configService, QWidget *parent = nullptr);
    ~SeatTypeDialog();
    void setUp();
    void updateSelectedTips(int leftCount, int rightCount);
    void setSelectedSeatType();
    void setUnselectedSeatType();
    void clearSelectedSeatType();
    void clearUnSelectedSeatType();
    void moveUpSeatType();
    void moveDownSeatType();
    void enterGrabTicketMode();
    void exitGrabTicketMode();
    // 可选席别总数（左列未选 + 右列已选），供清单显示"未选择（可选 N）"。
    int candidateCount() const;
    // 从 SelectionModel 快照重绘两侧列表：纯输出，不回写模型或配置。
    void renderFromSnapshot(const QList<QString> &selected);

signals:
    // 选中变化只报"显示什么"，标签由主窗口写：对话框不再反向依赖 MainWindow。
    void selectedTipsChanged(const QString &tips);

public:
    DoubleListWidget *dListWidget;

private:
    void showEvent(QShowEvent *event) override;
    void refreshStudentTicketHint();
    // 列表变化时把结果写进选择模型；主窗口不再反向查询本对话框。
    void syncSelection();
    // 把当前顺序与选择写回持久化配置（数量变化与顺序变化共用）。
    void persistSelection();

    SelectionModel *m_selection = nullptr;

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;
    QLabel *m_lockHint = nullptr;   // L60：抢票中锁定与策略下一轮生效说明
    QLabel *m_studentHint = nullptr; // 学生票模式仅支持一等座/二等座
    bool m_updatingFromModel = false;
};

#endif // SEATTYPEDIALOG_H
