#ifndef COMPLETEREDIT_H
#define COMPLETEREDIT_H

#include <QByteArray>
#include <QCompleter>
#include <QLineEdit>
#include <QString>
#include <QStringListModel>
#include <memory>

class QInputMethodEvent;
class QKeyEvent;
class StationCompletionIndex;
class StationCompletionModel;

// 站名输入补全器。
//
// 候选查询只走 StationCompletionIndex：输入变化由 CompleteEdit 适配后调用 update()，
// update() 是唯一的重算入口；不再保留按字节计数的回退栈。
class InputCompleter : public QCompleter
{
    Q_OBJECT

public:
    explicit InputCompleter(std::shared_ptr<const StationCompletionIndex> index,
                            QObject *parent = nullptr);
    ~InputCompleter() override;

    Q_DISABLE_COPY_MOVE(InputCompleter)

    void update(const QByteArray &word);
    QString word() const { return QString::fromUtf8(m_word); }
    // L51：无匹配时弹层显示的不可选中占位项文案。
    QString placeholderText() const;
    bool isPlaceholderVisible() const { return m_placeholder; }

    // 用户选中候选项时把站名交出去，由持有者记录使用次数。
    void noteActivated(const QString &completion);

signals:
    void stationActivated(const QByteArray &stationName);

private:
    std::shared_ptr<const StationCompletionIndex> m_index;
    StationCompletionModel *m_model = nullptr;
    bool m_placeholder = false;
    QByteArray m_word;
};

class CompleteEdit : public QLineEdit
{
    Q_OBJECT

public:
    explicit CompleteEdit(QWidget *parent = nullptr);
    ~CompleteEdit() override;

    void setCompleter(InputCompleter *completer);
    InputCompleter *completer() const { return c; }

protected:
    // Tab/Backtab 在 QWidget::event 里就会先触发焦点切换，不进 keyPressEvent，
    // 因此弹层打开时的 Tab 须在 event() 提前拦截。
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;

private slots:
    void onTextEdited(const QString &text);
    void insertCompletion(const QString &completion);

private:
    InputCompleter *c = nullptr;
};

#endif // COMPLETEREDIT_H
