#include "app/views/widgets/bedwidget.h"
#include "core/domain/literals.h"
#include <QLabel>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QSignalBlocker>


BedWidget::BedWidget(QWidget *widget): QWidget(widget)
{
    const QString bedNames[3] = {_("上铺数量"), _("中铺数量"), _("下铺数量")};
    for (int i = 0; i < 3; i++) {
        bedNumSbox[i] = new QSpinBox;
        bedNumSbox[i]->setMinimum(0);
        bedNumSbox[i]->setMaximum(5);
        bedNumSbox[i]->setValue(0);
        bedNumSbox[i]->setAccessibleName(bedNames[i]);
        connect(bedNumSbox[i], QOverload<int>::of(&QSpinBox::valueChanged),
                this, &BedWidget::bedsChanged);
    }
    QLabel *label = new QLabel;
    label->setText(_("上铺："));
    QHBoxLayout *hLayout = new QHBoxLayout;
    hLayout->addWidget(label);
    bedNumSbox[0]->setFixedSize(100, 25);
    hLayout->addWidget(bedNumSbox[0]);
    hLayout->addStretch();
    QVBoxLayout *vLayout = new QVBoxLayout;
    vLayout->addLayout(hLayout);

    label = new QLabel;
    label->setText(_("中铺："));
    hLayout = new QHBoxLayout;
    hLayout->addWidget(label);
    bedNumSbox[1]->setFixedSize(100, 25);
    hLayout->addWidget(bedNumSbox[1]);
    hLayout->addStretch();
    vLayout->addStretch();
    vLayout->addLayout(hLayout);
    vLayout->addStretch();

    label = new QLabel;
    label->setText(_("下铺："));
    hLayout = new QHBoxLayout;
    hLayout->addWidget(label);
    bedNumSbox[2]->setFixedSize(100, 25);
    hLayout->addWidget(bedNumSbox[2]);
    hLayout->addStretch();
    vLayout->addLayout(hLayout);
    vLayout->addStretch();

    setLayout(vLayout);
}

BedWidget::~BedWidget()
{

}

void BedWidget::clearSelectedBeds()
{
    // 清空是一次原子变更：屏蔽三个 SpinBox 的逐次通知，确有变化才发一次。
    bool changed = false;
    for (int i = 0; i < 3; ++i) {
        const QSignalBlocker blocker(bedNumSbox[i]);
        if (bedNumSbox[i]->value() != 0) {
            bedNumSbox[i]->setValue(0);
            changed = true;
        }
    }
    if (changed) {
        emit bedsChanged();
    }
}

int BedWidget::getChoosedBeds(enum BedPosition pos)
{
    if (pos < 0 || pos > BEDLOW) {
        return 0;
    }

    return bedNumSbox[pos]->value();
}

void BedWidget::setChoosedBeds(int high, int middle, int low)
{
    const int values[3] = {high, middle, low};
    for (int i = 0; i < 3; ++i) {
        const QSignalBlocker blocker(bedNumSbox[i]);
        bedNumSbox[i]->setValue(values[i]);
    }
}
