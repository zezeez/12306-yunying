#ifndef PASSENGERDIALOG_H
#define PASSENGERDIALOG_H
#include <QDialog>
#include <QPushButton>
#include "app/views/widgets/doublelistwidget.h"
#include "core/domain/passenger.h"

namespace net { class NetworkExecutor; }
class IPassengerService;
class SelectionModel;
class ConfigData;
class QLabel;
class QShowEvent;
namespace core { class ConfigService; }

class PassengerDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PassengerDialog(net::NetworkExecutor *executor, IPassengerService *query, SelectionModel *selection,
                            const ConfigData *config, core::ConfigService &configService,
                            QWidget *parent = nullptr);
    ~PassengerDialog();
    void setUp();
    void refreshPassengerInfo();
    void updateSelectedTips(int leftCount, int rightCount);
    void setUnselectedPassenger();
    // 参数是结构化乘车人身份；列表按 Passenger::operator== 判定"同一人"，
    // 展示串由 displayName() 统一生成，不在这里做字符串拼接或名字比较。
    void addSelectedPassenger(const core::Passenger &passenger);
    void addUnSelectedPassenger(const core::Passenger &passenger);
    void clearUnSelectedPassenger();
    void clearSelectedPassenger();
    void clearPassenger();
    // H4：会话切换时即使处于抢票锁定态也要清空弹窗名单。
    void clearPassengerForced();
    // 刷新回包：保留用户已排好的选中顺序，新增项追加到末尾；空态/失败由调用方提示。
    void applyPassengerLists(const QList<core::Passenger> &selected,
                             const QList<core::Passenger> &unselected);
    // 刷新按钮忙碌态与恢复。
    void setRefreshBusy(bool busy);
    // M21：弹窗内显示刷新失败原因，空串表示清除。
    void showRefreshError(const QString &reason);
    // 学生票票种限制与单笔订单 19 人上限提示，选择变化时刷新。
    void refreshHints();
    void moveUpPassenger();
    void moveDownPassenger();
    void enterGrabTicketMode();
    void exitGrabTicketMode();
    // 可选乘车人总数（左列未选 + 右列已选），供清单显示"未选择（可选 N）"。
    int candidateCount() const;

signals:
    // 选中变化只报"显示什么"，标签由主窗口写：对话框不再反向依赖 MainWindow。
    void selectedTipsChanged(const QString &tips);

public:
    DoubleListWidget *dListWidget;
    QPushButton *refreshPassengerPb;

private:
    void showEvent(QShowEvent *event) override;
    void refreshStudentTicketHint();
    void refreshPassengerLimitHint();
    // 列表变化时把结果写进选择模型；主窗口不再反向查询本对话框。
    void syncSelection();

    net::NetworkExecutor *m_executor = nullptr;
    IPassengerService *m_query = nullptr;
    SelectionModel *m_selection = nullptr;

    // 配置由调用方注入，对话框不再自取全局单例。
    const ConfigData *m_config = nullptr;
    core::ConfigService &m_configService;
    bool m_refreshBusy = false;
    QLabel *m_lockHint = nullptr;   // L60：抢票中锁定与策略下一轮生效说明
    QLabel *m_refreshErrorLabel = nullptr; // M21：弹窗内刷新失败原因
    QLabel *m_studentHint = nullptr;       // 学生票模式乘车人票种限制提示
    QLabel *m_limitHint = nullptr;         // 单笔订单人数上限提示
};

#endif // PASSENGERDIALOG_H
