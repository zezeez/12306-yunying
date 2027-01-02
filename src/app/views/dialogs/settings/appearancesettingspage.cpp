#include "app/views/dialogs/settings/appearancesettingspage.h"

#include "app/services/theme.h"
#include "core/config/configdata.h"
#include "core/config/config_service.h"
#include "core/domain/literals.h"

#include <QButtonGroup>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <tuple>

namespace app {

namespace {

// 主题预览选项：data 写入 Appearance/Theme；dark/split 描述预览小样。
struct ThemePreviewOption {
    QString data;
    QString label;
    bool dark;
    bool split; // 跟随系统：左右两半分别画浅色/深色小样
};

// 渐变预设预览选项：id 写入 Appearance/TopGradient；none=默认纯色。
struct GradientPreviewOption {
    QString id;
    QString label;
};

// 程序化绘制迷你窗口小样：上条为系统标题栏（画平色——渐变是各系统自己的
// 着色效果，属系统差异，应用侧不预判），下条为应用顶栏/菜单栏背景。
// gradientPair 非空时下条画该组横向渐变，否则画主题纯色卡片底。
QPixmap renderThemePreview(bool dark, bool split, const QPair<QColor, QColor> &gradientPair)
{
    QPixmap px(96 * 2, 48 * 2);
    px.setDevicePixelRatio(2.0);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    auto drawMock = [&p](const QRectF &r, bool darkMock, const QPair<QColor, QColor> &gradient) {
        p.setPen(Qt::NoPen);
        p.setBrush(darkMock ? QColor(0x17, 0x1D, 0x26) : QColor(0xF7, 0xF9, 0xFC));
        p.drawRoundedRect(r, 4, 4);
        // 系统标题栏条画平色：渐变是各系统的着色效果（系统差异），应用侧不预判。
        p.setBrush(darkMock ? QColor(0x1B, 0x20, 0x27) : QColor(0xEC, 0xEF, 0xF3));
        p.drawRect(QRectF(r.left() + 3, r.top() + 3, r.width() - 6, 9));
        QRectF header(r.left() + 3, r.top() + 14, r.width() - 6, 11);
        if (gradient.first.isValid()) {
            QLinearGradient fill(header.left(), 0, header.right(), 0);
            fill.setColorAt(0, gradient.first);
            fill.setColorAt(1, gradient.second);
            p.setBrush(QBrush(fill));
        } else {
            p.setBrush(darkMock ? QColor(0x1F, 0x29, 0x33) : QColor(0xFF, 0xFF, 0xFF));
        }
        p.drawRect(header);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(darkMock ? QColor(0x2A, 0x34, 0x3F) : QColor(0xC7, 0xDC, 0xF0), 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    };
    const QRectF full(0.5, 0.5, 95, 47);
    if (split) {
        drawMock(QRectF(full.left(), full.top(), full.width() / 2 - 1, full.height()), false, gradientPair);
        drawMock(QRectF(full.left() + full.width() / 2 + 1, full.top(),
                        full.width() / 2 - 1, full.height()), true, gradientPair);
    } else {
        drawMock(full, dark, gradientPair);
    }
    return px;
}

} // namespace

AppearanceSettingsPage::AppearanceSettingsPage(core::ConfigService &settings, const ConfigData *config,
                                               app::NotificationService *notifications, QObject *parent)
    : SettingsPage(settings, config, notifications, parent)
{
}

void AppearanceSettingsPage::build(QTabWidget *tab)
{
    QWidget *widget = new QWidget;
    QVBoxLayout *vLayout = new QVBoxLayout;

    // 主题：跟随系统/浅色/深色。渐变独立成下一行（Appearance/TopGradient），
    // 主题值不再编码渐变信息；旧版 light-gradient/dark-gradient 由
    // app::theme::effectiveTopGradient 读时迁移为粉蓝预设。
    QHBoxLayout *themeRow = new QHBoxLayout;
    themeRow->addWidget(new QLabel(tr("主题: ")));
    QButtonGroup *themeGroup = new QButtonGroup(this);
    themeGroup->setExclusive(true);
    const QList<std::tuple<QString, QString, bool, bool>> themeOptions = {
        {QStringLiteral("system"), tr("跟随系统"), false, true},
        {QStringLiteral("light"), tr("浅色"), false, false},
        {QStringLiteral("dark"), tr("深色"), true, false},
    };
    const QString savedTheme = m_settings
                                   .value(app::theme::modeSettingKey(), QStringLiteral("light"))
                                   .value<QString>();
    QList<QToolButton *> themeButtons;
    for (const auto &opt : themeOptions) {
        const QString &data = std::get<0>(opt);
        QToolButton *btn = new QToolButton;
        btn->setObjectName(QStringLiteral("themePreviewBtn"));
        btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        btn->setIcon(QIcon(renderThemePreview(std::get<2>(opt), std::get<3>(opt), {QColor(), QColor()})));
        btn->setIconSize(QSize(96, 48));
        btn->setText(std::get<1>(opt));
        btn->setCheckable(true);
        btn->setAccessibleName(std::get<1>(opt));
        btn->setProperty("themeSetting", data);
        if (data == savedTheme) {
            btn->setChecked(true);
        }
        themeGroup->addButton(btn);
        themeButtons.append(btn);
        themeRow->addWidget(btn);
    }
    if (themeGroup->checkedButton() == nullptr) {
        for (QToolButton *btn : themeButtons) {
            if (btn->property("themeSetting").value<QString>() == QStringLiteral("light")) {
                btn->setChecked(true);
            }
        }
    }
    for (QToolButton *btn : themeButtons) {
        connect(btn, &QToolButton::toggled, this, [this, btn](bool checked) {
            if (!checked) {
                return; // 互斥组里只有新选中项发 true，旧选中项发 false 直接忽略。
            }
            core::ConfigService &setting = m_settings;
            const QString value = btn->property("themeSetting").value<QString>();
            setting.setValue(app::theme::modeSettingKey(), value);
            emit appearanceThemeChanged(value);
        });
    }
    themeRow->addStretch();
    QGroupBox *themeBox = new QGroupBox(tr("主题"));
    themeBox->setLayout(themeRow);
    vLayout->addWidget(themeBox);

    // 顶栏渐变：none=默认背景（各主题现状），其余为若干组配色预设；
    // 色值随主题取浅色/暗色变体（QSS 侧按 [headerGradient="<id>"] 匹配）。
    QHBoxLayout *gradientRow = new QHBoxLayout;
    gradientRow->addWidget(new QLabel(tr("顶栏渐变: ")));
    QButtonGroup *gradientGroup = new QButtonGroup(this);
    gradientGroup->setExclusive(true);
    const QList<std::tuple<QString, QString, QColor, QColor>> gradientOptions = {
        {QStringLiteral("none"), tr("无（默认）"), QColor(), QColor()},
        {QStringLiteral("pinkblue"), tr("粉蓝"), QColor(0xFA, 0xF0, 0xEE), QColor(0xED, 0xF3, 0xF9)},
        {QStringLiteral("bluecyan"), tr("蔚蓝"), QColor(0xE9, 0xF1, 0xFB), QColor(0xE4, 0xF5, 0xF4)},
        {QStringLiteral("sunset"), tr("落日"), QColor(0xFD, 0xF0, 0xE0), QColor(0xFA, 0xE4, 0xE4)},
        {QStringLiteral("mint"), tr("青葱"), QColor(0xE9, 0xF6, 0xEC), QColor(0xE4, 0xF4, 0xF0)},
        {QStringLiteral("lavender"), tr("薰衣草"), QColor(0xF2, 0xED, 0xFA), QColor(0xEB, 0xEF, 0xFA)},
    };
    const QString savedGradient = m_settings
                                      .value(app::theme::topGradientSettingKey(), QStringLiteral("none"))
                                      .value<QString>();
    QList<QToolButton *> gradientButtons;
    for (const auto &opt : gradientOptions) {
        const QString &id = std::get<0>(opt);
        QToolButton *btn = new QToolButton;
        btn->setObjectName(QStringLiteral("themePreviewBtn"));
        btn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        btn->setIcon(QIcon(renderThemePreview(false, false, {std::get<2>(opt), std::get<3>(opt)})));
        btn->setIconSize(QSize(96, 48));
        btn->setText(std::get<1>(opt));
        btn->setCheckable(true);
        btn->setAccessibleName(std::get<1>(opt));
        btn->setProperty("gradientSetting", id);
        if (id == savedGradient) {
            btn->setChecked(true);
        }
        gradientGroup->addButton(btn);
        gradientButtons.append(btn);
        gradientRow->addWidget(btn);
    }
    if (gradientGroup->checkedButton() == nullptr) {
        for (QToolButton *btn : gradientButtons) {
            if (btn->property("gradientSetting").value<QString>() == QStringLiteral("none")) {
                btn->setChecked(true);
            }
        }
    }
    for (QToolButton *btn : gradientButtons) {
        connect(btn, &QToolButton::toggled, this, [this, btn](bool checked) {
            if (!checked) {
                return;
            }
            core::ConfigService &setting = m_settings;
            const QString value = btn->property("gradientSetting").value<QString>();
            setting.setValue(app::theme::topGradientSettingKey(), value);
            emit appearanceTopGradientChanged(value);
        });
    }
    gradientRow->addStretch();
    QGroupBox *gradientBox = new QGroupBox(tr("顶栏渐变"));
    gradientBox->setLayout(gradientRow);
    vLayout->addWidget(gradientBox);

    vLayout->addStretch();
    widget->setLayout(vLayout);
    tab->addTab(widget, tr("外观"));
}

} // namespace app
