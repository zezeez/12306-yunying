#include "app/views/widgets/customlabel.h"
#include <QKeyEvent>
#include <QStyle>

VarCodeLabel::VarCodeLabel(QWidget *parent) :
    QLabel(parent), area(9)
{
    QVector<mapArea>::iterator it;
    for (it = area.begin(); it != area.end(); ++it) {
        (*it).active = false;
        (*it).selected = false;
    }

    for (int i = 0; i < 9; i++) {
        picLabel[i].setParent(this);
        picLabel[i].hide();
        picLabel[i].setFixedSize(64, 64);
        picLabel[i].setPixmap(QPixmap(QStringLiteral(":/icon/images/selected.svg")));
    }
}

void VarCodeLabel::mouseMoveEvent(QMouseEvent *ev)
{
    QLabel::mouseMoveEvent(ev);
}

void VarCodeLabel::mousePressEvent(QMouseEvent *ev)
{
    if (ev->button() == Qt::LeftButton) {
        QPoint point;
        //point.setX(ev->x() + 10);
        //point.setY(ev->y() - 35);
        //point = ev->pos();
        point.setX(static_cast<int>(ev->position().x() + 20));
        point.setY(static_cast<int>(ev->position().y() - 35));
        int ar = getArea(static_cast<int>(ev->position().x()), static_cast<int>(ev->position().y()));
        if (ar > 0 && ar <= 8) {
            struct mapArea &ma = area[ar];
            ma.pos = point;
            if (!picLabel[ar].isVisible()) {
                picLabel[ar].move(static_cast<int>(ev->position().x() - 30), static_cast<int>(ev->position().y() - 45));
                picLabel[ar].show();
            } else {
                picLabel[ar].hide();
            }
            ma.selected = !ma.selected;
        }
    }
}

void VarCodeLabel::mouseReleaseEvent(QMouseEvent *ev)
{
    QLabel::mouseReleaseEvent(ev);
}

void VarCodeLabel::paintEvent(QPaintEvent *ev)
{
    QLabel::paintEvent(ev);
}

int VarCodeLabel::getArea(int x, int y)
{
    int w = width();
    int h = height();
    int xstep = w / 4;
    int ystep = (h - 45) / 2;
    int i, j;

    for (i = 0; i < 2; i++) {
        for (j = 0; j < 4; j++) {
            int xmax = xstep * (j + 1);
            int xmin = xstep * j;
            int ymax = ystep * (i + 1);
            int ymin = ystep * i;
            if (x >= xmin && x < xmax && y >= ymin + 45 && y < ymax + 42) {
                return i * 4 + j + 1;
            }
        }
    }
    return 0;
}

void VarCodeLabel::clearSelected()
{
    for (int i = 0; i < area.size(); i++) {
        area[i].selected = false;
    }
    for (int i = 0; i < 9; i++) {
        picLabel[i].hide();
    }
}

QVector<mapArea> &VarCodeLabel::getPoints()
{
    return area;
}

VarCodeLabel::~VarCodeLabel()
{

}


ClickLabel::ClickLabel(QWidget *parent) :
    QLabel(parent)
{
    // P0-9：自绘可点控件原本只能用鼠标，键盘用户完全够不到。
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover, true);
}

ClickLabel::~ClickLabel()
{

}

void ClickLabel::mousePressEvent(QMouseEvent *ev)
{
    QLabel::mousePressEvent(ev);
    emit clicked(static_cast<int>(ev->position().x()), static_cast<int>(ev->position().y()));
}

void ClickLabel::keyPressEvent(QKeyEvent *ev)
{
    if (ev->key() == Qt::Key_Space || ev->key() == Qt::Key_Enter
        || ev->key() == Qt::Key_Return) {
        emit clicked(-1, -1);
        ev->accept();
        return;
    }
    QLabel::keyPressEvent(ev);
}

CheckedLabel::CheckedLabel(QWidget *parent) : ClickLabel(parent)
{
    checkedIndicator.setParent(this);
    //checkedIndicator.setFixedSize(64, 64);
    checkedIndicator.setPixmap(QPixmap(QStringLiteral(":/icon/images/selected.svg")));
    setChecked(false);
}

CheckedLabel::~CheckedLabel()
{

}

void CheckedLabel::mousePressEvent(QMouseEvent *ev)
{
    // L53：点击也统一走 setChecked(true)，同步勾选图标、selected 属性与无障碍描述。
    setChecked(true);
    ClickLabel::mousePressEvent(ev);
}

void CheckedLabel::keyPressEvent(QKeyEvent *ev)
{
    if (ev->key() == Qt::Key_Space || ev->key() == Qt::Key_Enter
        || ev->key() == Qt::Key_Return) {
        setChecked(true);
    }
    ClickLabel::keyPressEvent(ev);
}

void CheckedLabel::setChecked(bool checked)
{
    // L53：勾选图只是视觉覆盖；动态属性 selected、无障碍描述与 QSS 刷新必须同步。
    checkedIndicator.setVisible(checked);
    setProperty("selected", checked);
    setAccessibleDescription(checked ? tr("已选") : tr("未选"));
    if (style() != nullptr) {
        style()->unpolish(this);
        style()->polish(this);
    }
    update();
}

void CheckedLabel::reSetCheckedPos()
{
    checkedIndicator.move(35, 0);
}

MultiAreaLabel::MultiAreaLabel(QWidget *parent, int areaCount, int areaWidth, int areaHeight) :
    QWidget(parent)
{
    count = areaCount;
    width = areaWidth;
    height = areaHeight;
    areaSel = 0;
    // 布局堆分配并由本 widget 经 setLayout 掌握所有权：addWidget 会把
    // CheckedLabel reparent 到本 widget，两者都由 Qt 父树统一回收。
    gridlayout = new QGridLayout(this);
    areaList.resize(areaCount);
    int row = 0, col = 0;
    for (int i = 0; i < areaCount; i++) {
        areaList[i] = new CheckedLabel(this);
        areaList[i]->setChecked(false);
        connect(areaList[i], &CheckedLabel::clicked, this, &MultiAreaLabel::areaClicked);
        gridlayout->addWidget(areaList[i], row, col);
        col++;
        if (col >= 4) {
            row++;
            col = 0;
        }
    }
    areaList[0]->setChecked(true);
    setLayout(gridlayout);
}

MultiAreaLabel::~MultiAreaLabel()
{
    // 不再手动 delete areaList：CheckedLabel 已挂到本 widget 父树，
    // 手动 delete 会与 QObject 父树析构构成 double free。
}

void MultiAreaLabel::setAreaCount(int c)
{
    count = c;
}

int MultiAreaLabel::areaCount() const
{
    return count;
}

void MultiAreaLabel::setAreaWidth(int w)
{
    width = w;
}

int MultiAreaLabel::areaWidth() const
{
    return width;
}

void MultiAreaLabel::setAreaHeight(int h)
{
    height = h;
}

int MultiAreaLabel::areaHeight() const
{
    return height;
}

void MultiAreaLabel::setAreaPixmap(int area, const QString &file)
{
    if (area >= count) {
        return;
    }

    areaList[area]->setPixmap(QPixmap(file));
    areaList[area]->reSetCheckedPos();
}

void MultiAreaLabel::setAreasPixmap(const QStringList &files)
{
    int n = static_cast<int>(qMin(count, files.size()));
    for (int i = 0; i < n; i++) {
        setAreaPixmap(i, files[i]);
    }
}

void MultiAreaLabel::setAreaAccessibleName(int area, const QString &name)
{
    if (area < 0 || area >= count) {
        return;
    }
    areaList[area]->setAccessibleName(name);
    areaList[area]->setToolTip(name);
    // 描述统一由 CheckedLabel::setChecked 派生，不再另挂只写“已选”的局部 lambda。
    areaList[area]->setAccessibleDescription(
        areaList[area]->property("selected").toBool() ? tr("已选") : tr("未选"));
}

void MultiAreaLabel::show()
{
    // 本 widget 现在是布局里的实际项：既要显示自己，也要显示旗下格子，
    // 否则隐藏时布局里会留下空白占位。
    QWidget::show();
    for (int i = 0; i < count; i++) {
        areaList[i]->show();
    }
}

void MultiAreaLabel::hide()
{
    QWidget::hide();
    for (int i = 0; i < count; i++) {
        areaList[i]->hide();
    }
}

void MultiAreaLabel::areaClicked()
{
    CheckedLabel *l = dynamic_cast<CheckedLabel *>(sender());
    for (int i = 0; i < count; i++) {
        if (areaList[i] != l) {
            areaList[i]->setChecked(false);
        } else {
            areaSel = i;
            areaList[i]->setChecked(true);
        }
    }
    emit clicked(areaSel);
}

QGridLayout *MultiAreaLabel::layout()
{
    return gridlayout;
}

void MultiAreaLabel::setAreaSelected(int area)
{
    // 程序化选中必须同步 areaSel：否则 areaSelected() 仍返回旧值，
    // 下一次点击回调里读到的就是过期的支付方式/格子索引。
    if (area >= 0 && area < count) {
        for (int i = 0; i < count; i++) {
            areaList[i]->setChecked(false);
        }
        areaList[area]->setChecked(true);
        areaSel = area;
    }
}

int MultiAreaLabel::areaSelected() const
{
    return areaSel;
}
