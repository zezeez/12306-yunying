#include "app/views/dialogs/filterdialog.h"
#include "app/services/layout_metrics.h"

#include "core/config/config_service.h"
#include "core/config/configdata.h"
#include "core/config/config_keys.h"
#include <QCheckBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QWidget>

// 紧凑流式布局：统一用基础水平间距从左到右排列，放不下自动换行，
// 行尾剩余宽度留空（不拉伸）。需要换行行为而 Qt 无内置流式布局，
// 故按 Qt 官方 FlowLayout 模式实现这个小的 QLayout 子类。
class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(int hSpace = 10, int vSpace = 6)
        : m_hSpace(hSpace), m_vSpace(vSpace)
    {
        setContentsMargins(0, 0, 0, 0);
    }
    ~FlowLayout() override
    {
        while (QLayoutItem *item = takeAt(0)) {
            delete item;
        }
    }

    void addItem(QLayoutItem *item) override { m_items.append(item); }
    Qt::Orientations expandingDirections() const override { return Qt::Horizontal; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override
    {
        return doLayout(QRect(0, 0, width, 0), true);
    }
    int count() const override { return m_items.size(); }
    QLayoutItem *itemAt(int index) const override { return m_items.value(index); }
    QLayoutItem *takeAt(int index) override
    {
        return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
    }
    void setGeometry(const QRect &rect) override
    {
        QLayout::setGeometry(rect);
        doLayout(rect, false);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override
    {
        QSize size;
        for (const QLayoutItem *item : m_items) {
            size = size.expandedTo(item->minimumSize());
        }
        const QMargins margins = contentsMargins();
        size += QSize(margins.left() + margins.right(), margins.top() + margins.bottom());
        return size;
    }

private:
    struct Row {
        QVector<int> indexes;
        int sumWidth = 0;   // 仅内容宽度之和，不含间隔
        int height = 0;
    };

    int doLayout(const QRect &rect, bool testOnly) const
    {
        const QMargins margins = contentsMargins();
        const int left = rect.x() + margins.left();
        const int availWidth = rect.width() - margins.left() - margins.right();

        // 贪心分行：当前排剩余宽度放不下下一项时换行，行尾留空、不拉伸。
        QList<Row> rows;
        Row current;
        for (int i = 0; i < m_items.size(); ++i) {
            const int itemWidth = m_items.at(i)->sizeHint().width();
            if (!current.indexes.isEmpty()
                && current.sumWidth + m_hSpace + itemWidth > availWidth) {
                rows.append(current);
                current = Row();
            }
            current.sumWidth += (current.indexes.isEmpty() ? 0 : m_hSpace) + itemWidth;
            current.indexes.append(i);
            current.height = qMax(current.height, m_items.at(i)->sizeHint().height());
        }
        if (!current.indexes.isEmpty()) {
            rows.append(current);
        }

        int y = rect.y() + margins.top();
        if (testOnly) {
            for (int r = 0; r < rows.size(); ++r) {
                if (r > 0) {
                    y += m_vSpace;
                }
                y += rows.at(r).height;
            }
            return y + margins.bottom();
        }
        // 摆放：每排统一基础间距、靠左排列，行尾留空。
        for (const Row &row : rows) {
            int cx = left;
            for (int idx : row.indexes) {
                QLayoutItem *item = m_items.at(idx);
                item->setGeometry(QRect(QPoint(cx, y), item->sizeHint()));
                cx += item->sizeHint().width() + m_hSpace;
            }
            y += row.height + m_vSpace;
        }
        return y;
    }

    QList<QLayoutItem *> m_items;
    int m_hSpace;
    int m_vSpace;
};

FilterDialog::FilterDialog(core::ConfigService &settings, const ConfigData *config,
                           QWidget *parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_config(config)
{
    // 车次字头都是 ASCII 码，按码位当下标，128 足够覆盖全部字头。
    m_trainTypeShowVec.resize(128);

    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->setContentsMargins(12, 12, 12, 12);
    vLayout->setSpacing(8);
    QVBoxLayout *vlayout1 = new QVBoxLayout;
    QCheckBox *cbAll = new QCheckBox(tr("全选"));
    QCheckBox *cbFuxingTrain = new QCheckBox(tr("复兴"));
    QCheckBox *cbZiNengTrain = new QCheckBox(tr("智能"));
    QCheckBox *cbDongGanTrain = new QCheckBox(tr("动感"));
    QCheckBox *cbGTrain = new QCheckBox(tr("G-高铁"));
    QCheckBox *cbDTrain = new QCheckBox(tr("D-动车"));
    QCheckBox *cbCTrain = new QCheckBox(tr("C-城际"));
    QCheckBox *cbZTrain = new QCheckBox(tr("Z-直快"));
    QCheckBox *cbTTrain = new QCheckBox(tr("T-特快"));
    QCheckBox *cbKTrain = new QCheckBox(tr("K-快速"));
    QCheckBox *cbOTrain = new QCheckBox(tr("其他"));
    // 新版车次编排新增的字头：X（350 以上）、S（市郊）、N（140 快速）、V（120 普速）、Y（旅游）。
    QCheckBox *cbXTrain = new QCheckBox(tr("X-新时速"));
    QCheckBox *cbSTrain = new QCheckBox(tr("S-市郊"));
    QCheckBox *cbNTrain = new QCheckBox(tr("N-快速"));
    QCheckBox *cbVTrain = new QCheckBox(tr("V-普速"));
    QCheckBox *cbYTrain = new QCheckBox(tr("Y-旅游"));
    // 15 个车型开关与字符键一一对应。按用户要求，本项筛选只作为本次运行的
    // 内存视图状态，不持久化（因此也不写任何配置键），仅修正三态同步与过滤逻辑。
    const QVector<QPair<QCheckBox *, char>> typeBoxes = {
        {cbFuxingTrain, '1'}, {cbZiNengTrain, '5'}, {cbDongGanTrain, 'd'},
        {cbGTrain, 'G'}, {cbDTrain, 'D'}, {cbCTrain, 'C'},
        {cbZTrain, 'Z'}, {cbTTrain, 'T'}, {cbKTrain, 'K'},
        {cbOTrain, 'O'}, {cbXTrain, 'X'}, {cbSTrain, 'S'},
        {cbNTrain, 'N'}, {cbVTrain, 'V'}, {cbYTrain, 'Y'},
    };
    auto syncAllState = [this, cbAll, typeBoxes]() {
        int checkedCount = 0;
        for (const auto &entry : typeBoxes) {
            if (entry.first->isChecked()) {
                ++checkedCount;
            }
        }
        const QSignalBlocker blocker(cbAll);
        cbAll->setTristate(true);
        cbAll->setCheckState(checkedCount == typeBoxes.size() ? Qt::Checked
                             : checkedCount == 0 ? Qt::Unchecked : Qt::PartiallyChecked);
    };
    for (const auto &entry : typeBoxes) {
        connect(entry.first, &QCheckBox::toggled, this, [=](bool checked) {
            setTrainTypeVisible(entry.second, checked);
            syncAllState();
        });
    }
    connect(cbAll, &QCheckBox::clicked, this, [=](bool checked) {
        for (const auto &entry : typeBoxes) {
            const QSignalBlocker blocker(entry.first);
            entry.first->setChecked(checked);
            setTrainTypeVisible(entry.second, checked);
        }
        syncAllState();
    });
    m_trainTypeShowVec.fill(true);
    for (const auto &entry : typeBoxes) {
        entry.first->setChecked(true);
    }
    syncAllState();
    // L63 + 用户要求：车型用 FlowLayout——沿用原始横向排布观感（统一 10px
    // 间距、靠左），但宽度放不下时自动换行，不再硬塞、也不出横向滚动条。
    cbAll->setObjectName(QStringLiteral("trainTypeAllCb"));
    cbAll->setAccessibleName(tr("全选车型"));
    FlowLayout *typeFlow = new FlowLayout(10, 6);
    typeFlow->setObjectName(QStringLiteral("trainTypeFlowLayout"));
    typeFlow->addWidget(cbAll);
    for (const auto &entry : typeBoxes) {
        typeFlow->addWidget(entry.first);
    }
    vlayout1->addLayout(typeFlow);

    // 初值来自已装载的配置，不能在这里硬写 24，否则每次打开筛选页都会把用户的选择覆盖掉。
    const ConfigData *configData = m_config;

    // 过滤同城站：12306 按城市查票时会把同城其它站的车次也混进结果
    // （查“北京”会返回北京南/北京西）。勾选后表格只显示站名与查询站名
    // 精确相等的车次；只影响显示，不改抢票选车的结果。
    QCheckBox *sameCityCb = new QCheckBox(tr("过滤同城站"));
    sameCityCb->setToolTip(tr("按城市查询时，12306 会返回同城其它车站的车次。\n"
                              "勾选后只显示出发站、到达站都与查询站名完全相同的车次；\n"
                              "仅影响余票表格显示，不影响抢票选车。"));
    sameCityCb->setChecked(configData->generalSetting.filterSameCityStation);
    connect(sameCityCb, &QCheckBox::toggled, this, [this](bool checked) {
        m_settings.setValue(core::kSettingFilterSameCityStation, checked);
        emit filterChanged();
    });
    vlayout1->addWidget(sameCityCb);

    QLabel *label = new QLabel(tr("出发时间: "));
    QSpinBox *sbTime = new QSpinBox;
    sbTime->setKeyboardTracking(false); // #6：逐键提交会写配置并触发刷新
    sbTime->setMinimum(0);
    sbTime->setMaximum(23);
    QLabel *label1 = new QLabel(tr("点 - "));
    QSpinBox *sbTime1 = new QSpinBox;
    sbTime1->setKeyboardTracking(false);
    sbTime1->setMinimum(1);
    sbTime1->setMaximum(24);

    const int departStart = qBound(0, configData->generalSetting.startTimeRange1, 23);
    const int departEnd = qBound(departStart + 1, configData->generalSetting.startTimeRange2, 24);
    sbTime->setValue(departStart);
    sbTime1->setValue(departEnd);
    connect(sbTime, &QSpinBox::valueChanged, this, [this, sbTime1](int value) {
        if (value >= sbTime1->value()) {
            sbTime1->setValue(value + 1);
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingDepartureStartHour, value);
        emit filterChanged();
    });
    connect(sbTime1, &QSpinBox::valueChanged, this, [this, sbTime](int value) {
        if (value <= sbTime->value()) {
            sbTime->setValue(value - 1);
        }
        core::ConfigService &setting = m_settings;
        setting.setValue(core::kSettingDepartureEndHour, value);
        emit filterChanged();
    });
    QLabel *label2 = new QLabel(tr("点"));
    label->setBuddy(sbTime);
    sbTime->setAccessibleName(tr("出发时间起始小时"));
    sbTime1->setAccessibleName(tr("出发时间截止小时"));
    QHBoxLayout *hLayout = new QHBoxLayout;
    hLayout->addWidget(label);
    hLayout->addWidget(sbTime);
    hLayout->addWidget(label1);
    hLayout->addWidget(sbTime1);
    hLayout->addWidget(label2);
    hLayout->addStretch();

    vlayout1->addLayout(hLayout);
    // M28：车型显隐仅本次运行有效，与设置页「修改即时保存」存在例外，
    // 常驻说明避免用户重启后误以为设置被重置。
    QLabel *trainTypeHint = new QLabel(tr("车型显隐仅本次运行有效，重启后恢复全选"));
    trainTypeHint->setObjectName(QStringLiteral("settingsHint"));
    trainTypeHint->setWordWrap(true);
    vlayout1->addWidget(trainTypeHint);

    QGroupBox *group = new QGroupBox(tr("筛选"), this);
    group->setLayout(vlayout1);
    vLayout->addWidget(group);

    QLabel *closeHint = new QLabel(tr("更改即时生效，关闭即可"), this);
    closeHint->setObjectName(QStringLiteral("settingsHint"));
    closeHint->setWordWrap(true);
    vLayout->addWidget(closeHint);

    QPushButton *donePb = new QPushButton(tr("完成"), this);
    donePb->setObjectName(QStringLiteral("primaryButton"));
    donePb->setDefault(true);
    donePb->setAccessibleName(tr("完成并关闭筛选条件"));
    connect(donePb, &QPushButton::clicked, this, [this]() { hide(); });
    QHBoxLayout *buttonRow = new QHBoxLayout;
    buttonRow->addStretch();
    buttonRow->addWidget(donePb);
    buttonRow->addStretch();
    vLayout->addLayout(buttonRow);

    setLayout(vLayout);
    setWindowTitle(tr("查看•修改筛选"));
    resize(app::ui::kFilterDialogWidth, app::ui::kFilterDialogHeight);
}

QVector<bool> FilterDialog::visibleTrainTypes() const
{
    return m_trainTypeShowVec;
}

void FilterDialog::setTrainTypeVisible(char code, bool visible)
{
    const int index = static_cast<unsigned char>(code);
    if (index >= 0 && index < m_trainTypeShowVec.size()) {
        m_trainTypeShowVec[index] = visible;
        emit filterChanged();
    }
}
