#include "app/flows/stopstationflow.h"

#include "app/presentation/traintablecontroller.h"
#include "core/config/configdata.h"
#include "core/domain/user_config.h"
#include "app/views/traintablecolumn.h"
#include "core/domain/literals.h"
#include "net/transport/networkexecutor.h"
#include "net/contracts/iqueryservice.h"
#include "net/contracts/iqueryservice.h"

#include <QDialog>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTableView>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

StopStationFlow::StopStationFlow(net::NetworkExecutor *executor, IQueryService *query, ConfigData *config, TrainTableController *table,
                                 QWidget *dialogParent, QObject *parent)
    : QObject(parent)
    , m_executor(executor)
    , m_query(query)
    , m_config(config)
    , m_table(table)
    , m_dialogParent(dialogParent)
{
}

void StopStationFlow::querySelected()
{
    QItemSelectionModel *modelSelection = m_table->view()->selectionModel();
    QModelIndexList indexList= modelSelection->selectedRows();
    QList<int> columns = {
        ETRAINNOCOL,
        EFROMSTATIONCOL,
        ETOSTATIONCOL
    };
    QList<QString> args;

    if (!indexList.isEmpty()) {
        const QStandardItemModel *itemModel;
        const QStandardItem *item;
        for (auto &col : columns) {
            itemModel = dynamic_cast<const QStandardItemModel *>(indexList[0].model());
            item = dynamic_cast<const QStandardItem *>(itemModel->item(indexList[0].row(), col));
            QString data = item->data(Qt::UserRole).toString();
            if (!data.isEmpty()) {
                args.push_back(data);
            }
        }

        if (args.size() == columns.size()) {
            if (!(*m_config).getUserConfig().tourDate.isEmpty()) {
                args.push_back((*m_config).getUserConfig().tourDate);
                m_executor->post([query = m_query, args]() { query->queryTrainStopStation(args, EQUERYSTOPSTATIONSHOW); });
            }
        }
    }
}

void StopStationFlow::show(const QVariantMap &data)
{
    QVariantMap data1 = data[_("data")].toMap();
    if (!data.isEmpty()) {
        QStringList headers = {
            _("站序"),
            _("站名"),
            _("到站时间"),
            _("出站时间"),
            _("停靠时间")
        };
        QStringList columnsData = {
                               _("station_no"),
            _("station_name"),
            _("arrive_time"),
            _("start_time"),
            _("stopover_time")
        };
        QString disp;
        QVariantList data2 = data1[_("data")].toList();
        QTableWidget *tw = new QTableWidget(data2.length(), headers.size());
        tw->setHorizontalHeaderLabels(headers);
        tw->setSelectionMode(QAbstractItemView::NoSelection);
        tw->setEditTriggers(QAbstractItemView::NoEditTriggers);

        for (int i = 0; i < data2.length(); i++) {
            QVariantMap data3 = data2[i].toMap();
            QString s;
            if (i == 0) {
                s = data3[_("station_train_code")].toString();
                disp += s + _("  ");
                s = data3[_("start_station_name")].toString();
                disp += s + _("->");
                s = data3[_("end_station_name")].toString();
                disp += s + _("  ");
                s = data3[_("train_class_name")].toString();
                disp += s.isEmpty() ? _("  ") : s + _("  ");
                s = data3[_("service_type")].toString();
                disp += s == '0' ? _("无空调") : _("有空调");
            }
            int j = 0;
            for (auto &column : columnsData) {
                s = data3[column].toString();
                QTableWidgetItem *item = new QTableWidgetItem(s);
                item->setToolTip(s);
                tw->setItem(i, j, item);
                j++;
            }
        }
        QDialog m(m_dialogParent);
        QLabel l(disp);
        QVBoxLayout vlayout;
        if (tw->rowCount()) {
            tw->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
            //tw->resizeColumnsToContents();
            vlayout.addWidget(&l);
            vlayout.addWidget(tw);
            m.setLayout(&vlayout);
            m.setWindowTitle(_("停靠站信息"));
            m.resize(350, 250);
            m.exec();
        }
        delete tw;
    }
}

} // namespace app
