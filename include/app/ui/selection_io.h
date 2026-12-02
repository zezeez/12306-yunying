#ifndef APP_UI_SELECTION_IO_H
#define APP_UI_SELECTION_IO_H

#include <QString>

namespace app {

// 查询分析器在界面线程读走的一份选座快照。它只是值，不持有任何控件指针，
// 因此可以安全地投递到后续的命令里；控件仍在 SelectionPanel 手里。
struct SeatChoice
{
    QString seats;
    int bedLow = 0;
    int bedMiddle = 0;
    int bedHigh = 0;
};

} // namespace app

#endif // APP_UI_SELECTION_IO_H
