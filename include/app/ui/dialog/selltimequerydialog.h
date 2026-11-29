#ifndef SELLTIMEQUERYDIALOG_H
#define SELLTIMEQUERYDIALOG_H
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include "app/ui/widget/completeedit.h"

class NetHelper;

class SellTimeQueryDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SellTimeQueryDialog(NetHelper *nh, QWidget *parent = nullptr);
    ~SellTimeQueryDialog();
    void setup();
    QString getInputStaCode();
    void queryScName();
    void queryScNameReply(QVariantMap &varMap);
    void queryAllCacheSaleTime();
    void queryAllCacheSaleTimeReply(QVariantMap &varMap);
    void queryLcTime();
    void queryLcTimeReply(QVariantMap &varMap);
    void setQueryText(const QString &text);
    void setCompleter(InputCompleter *ic);

private:
    NetHelper *nh = nullptr;
    QLabel *msgLabel;
    QLabel *dispLabel;
    CompleteEdit *queryStaLe;
    QMap<QString, QString> cityStaName;
};

#endif // SELLTIMEQUERYDIALOG_H
