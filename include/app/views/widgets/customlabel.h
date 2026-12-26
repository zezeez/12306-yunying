#ifndef CUSTOMLABEL_H
#define CUSTOMLABEL_H
#include <QLabel>
#include <QGridLayout>

struct mapArea {
    bool active;
    bool selected;
    QPoint pos;
    QPixmap pixmap;
};

class VarCodeLabel : public QLabel
{
    Q_OBJECT
public:
    explicit VarCodeLabel(QWidget *parent = nullptr);
    ~VarCodeLabel() override;
    int getArea(int x, int y);
    QVector<mapArea> &getPoints();
    void clearSelected();

protected:
    void mouseMoveEvent(QMouseEvent *ev) override;
    void mousePressEvent(QMouseEvent *ev) override;
    void mouseReleaseEvent(QMouseEvent *ev) override;
    virtual void paintEvent(QPaintEvent* event) override;

private:
    QVector<mapArea> area;
    QLabel picLabel[9];
};

class ClickLabel : public QLabel
{
    Q_OBJECT
public:
    ClickLabel(QWidget *parent = nullptr);
    ~ClickLabel();

protected:
    void mousePressEvent(QMouseEvent *ev) override;
    // P0-9：自绘可点控件补键盘可达性——焦点可见 + Space/Enter 触发，
    // 与真实按钮的交互契约对齐（点击槽都忽略坐标，键盘传 -1 即可）。
    void keyPressEvent(QKeyEvent *ev) override;
Q_SIGNALS:
    void clicked(int x, int y);
};

class CheckedLabel : public ClickLabel
{
    Q_OBJECT
public:
    explicit CheckedLabel(QWidget *parent = nullptr);
    ~CheckedLabel() override;
    void setChecked(bool checked);
    void reSetCheckedPos();

protected:
    void mousePressEvent(QMouseEvent *ev) override;
    void keyPressEvent(QKeyEvent *ev) override;
    //virtual void paintEvent(QPaintEvent* event) override;

private:
    QLabel checkedIndicator;
};

class MultiAreaLabel : public QWidget
{
    Q_OBJECT
public:
    explicit MultiAreaLabel(QWidget *parent = nullptr, int areaCount = 8, int areaWidth = 64, int areaHeight = 64);
    ~MultiAreaLabel();
    void setAreaCount(int c);
    int areaCount() const;
    void setAreaWidth(int w);
    int areaWidth() const;
    void setAreaHeight(int h);
    int areaHeight() const;
    void setAreaPixmap(int area, const QString &file);
    void setAreasPixmap(const QStringList &files);
    // 为键盘/读屏用户给每个支付方式格子提供文字名称与选中态描述。
    void setAreaAccessibleName(int area, const QString &name);
    void show();
    void hide();
    void areaClicked();
    QGridLayout *layout();
    void setAreaSelected(int area);
    int areaSelected() const;
    // L64：按 areaSel 统一刷新各格勾选图、selected 属性与 accessibleDescription。
    void syncSelectionState();

Q_SIGNALS:
    void clicked(int area);

private:
    int count;
    int width;
    int height;
    int areaSel;
    // 布局必须堆分配并由本 widget 经 setLayout 掌握所有权：旧实现是值成员，
    // 却被 addLayout() 交给 Qt 布局树，布局析构时会对内嵌对象地址调用
    // operator delete，触发 RtlValidateHeap 堆损坏（0xc0000374）。
    QGridLayout *gridlayout = nullptr;
    QList<CheckedLabel *> areaList;
};

#endif // CUSTOMLABEL_H
