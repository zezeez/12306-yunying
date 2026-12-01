#ifndef APP_UI_WIDGET_QUERYPANEL_H
#define APP_UI_WIDGET_QUERYPANEL_H

#include <QObject>
#include <QString>
#include <QDate>

#include "core/domain/station_directory.h"

class ConfigData;
class CompleteEdit;
class InputCompleter;
class QDateEdit;
class QHBoxLayout;
class QPushButton;
class QWidget;

namespace app {

// 车票查询条件那一行：出发站、到达站、换站、日期、查询、余票/票价切换。
//
// 站名到三字码的解析、条件写回配置、以及"条件变了要清空已选车次"的判定都收在这里，
// 主窗口只接 queryRequested() 去发网络请求。补全器由 installCompleters() 注入，
// 面板本身不认识网络层：日志与命令都由主窗口转发。
class QueryPanel : public QObject
{
    Q_OBJECT

public:
    QueryPanel(ConfigData *config, StationDirectory *directory, QWidget *parent = nullptr);

    QWidget *widget() const { return m_widget; }
    // 过渡期把"试听音乐""开始"这类不属于查询条件的按钮接到同一行。
    void appendWidget(QWidget *w);

    // 三个站名补全器共用同一份数据与样式，调用方不必重复三遍。
    static InputCompleter *createCompleter(const StationDirectory &dir, QObject *parent);
    void installCompleters(const StationDirectory &dir);
    bool hasCompleter() const;

    void restoreFromConfig();
    // true 表示抓票流程进行中：查询条件与切换按钮一并禁用。
    void setFlowBusy(bool busy);
    void setShowPriceLabel(bool showPrice);

signals:
    void queryRequested();
    void showTypeToggled();
    // 出发站/到达站/日期发生变化：主窗口据此清空已选车次并重新查询中间站。
    void selectionChanged();
    void logMessage(const QString &message);

private slots:
    void onFromEdited();
    void onToEdited();
    void onDateChanged(const QDate &date);
    void onSwapClicked();

private:
    ConfigData *m_config = nullptr;
    StationDirectory *m_directory = nullptr;
    QWidget *m_widget = nullptr;
    QHBoxLayout *m_row = nullptr;
    CompleteEdit *m_fromLe = nullptr;
    CompleteEdit *m_toLe = nullptr;
    QPushButton *m_swapPb = nullptr;
    QPushButton *m_queryPb = nullptr;
    QPushButton *m_showTypePb = nullptr;
    QDateEdit *m_dateDe = nullptr;
    QString m_lastFromCode;
    QString m_lastToCode;
};

} // namespace app

#endif // APP_UI_WIDGET_QUERYPANEL_H
