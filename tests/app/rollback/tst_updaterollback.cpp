#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "app/services/updaterollback.h"
#include "core/update/update_install.h"

// 启动时的更新对账。
//
// 版本指针（.yunying_current）记录"当前应当运行哪个版本"，但指针本身不生效：
// 必须有人读它。这里守住三件事：
//   * 上一次更新没走完（新版本起不来）→ 指针退回上一版本，标记清掉；
//   * 标记指向的就是当前版本 → 不能提前清（那是那次更新本身，还要观察它）；
//   * 没有标记 → 什么都不做。
class UpdateRollbackTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();

    void noPendingUpdateMeansNothingToDo();
    void pendingForCurrentVersionIsKeptForObservation();
    void pendingForOtherVersionRestoresPreviousPointer();
    void pendingForOtherVersionIsClearedAfterRollback();
    void markHealthyClearsPendingForCurrentVersion();
    void markHealthyIgnoresPendingForOtherVersion();
    void markHealthyWithoutPendingIsHarmless();

private:
    QTemporaryDir m_dir;
    QString m_root;
    int m_caseIndex = 0;
};

void UpdateRollbackTest::initTestCase()
{
    QVERIFY(m_dir.isValid());
}

void UpdateRollbackTest::init()
{
    m_root = QDir(m_dir.path()).filePath(QStringLiteral("case%1").arg(m_caseIndex++));
    QVERIFY(QDir().mkpath(m_root));
}

void UpdateRollbackTest::noPendingUpdateMeansNothingToDo()
{
    const auto outcome = app::UpdateRollback::reconcileOnStartup(m_root, QStringLiteral("yuny_1.0"));
    QVERIFY(!outcome.rolledBack);
    QVERIFY(outcome.pendingTarget.isEmpty());
}

void UpdateRollbackTest::pendingForCurrentVersionIsKeptForObservation()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    // 本次启动正是那次更新本身：标记要留着，等它确认可用时再清。
    const auto outcome = app::UpdateRollback::reconcileOnStartup(m_root, QStringLiteral("yuny_1.1"));
    QVERIFY(!outcome.rolledBack);
    QCOMPARE(outcome.pendingTarget, QStringLiteral("yuny_1.1"));
    QVERIFY(core::update::readPendingUpdate(m_root).isValid());
}

// 上一次更新没走完：新版本起不来，指针必须退回旧版本。
void UpdateRollbackTest::pendingForOtherVersionRestoresPreviousPointer()
{
    QVERIFY(core::update::writeVersionPointer(m_root, QStringLiteral("yuny_1.1"), nullptr));
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    const auto outcome = app::UpdateRollback::reconcileOnStartup(m_root, QStringLiteral("yuny_1.0"));
    QVERIFY(outcome.rolledBack);
    QCOMPARE(outcome.restoredVersion, QStringLiteral("yuny_1.0"));
    QCOMPARE(core::update::readVersionPointer(m_root), QStringLiteral("yuny_1.0"));
}

void UpdateRollbackTest::pendingForOtherVersionIsClearedAfterRollback()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    app::UpdateRollback::reconcileOnStartup(m_root, QStringLiteral("yuny_1.0"));

    // 标记必须清掉：留着它，下次启动还会再退一次。
    QVERIFY(!core::update::readPendingUpdate(m_root).isValid());
}

// 走到"确认可用"：本次更新才算真的走完，标记清掉。
void UpdateRollbackTest::markHealthyClearsPendingForCurrentVersion()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.1");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    QVERIFY(app::UpdateRollback::markHealthy(m_root, QStringLiteral("yuny_1.1")));
    QVERIFY(!core::update::readPendingUpdate(m_root).isValid());
}

// 标记说的是别的版本：不是我们这次该清的。
void UpdateRollbackTest::markHealthyIgnoresPendingForOtherVersion()
{
    core::update::PendingUpdate pending;
    pending.targetDir = QStringLiteral("yuny_1.2");
    pending.previousDir = QStringLiteral("yuny_1.0");
    QVERIFY(core::update::writePendingUpdate(m_root, pending, nullptr));

    QVERIFY(!app::UpdateRollback::markHealthy(m_root, QStringLiteral("yuny_1.1")));
    QVERIFY(core::update::readPendingUpdate(m_root).isValid());
}

void UpdateRollbackTest::markHealthyWithoutPendingIsHarmless()
{
    QVERIFY(!app::UpdateRollback::markHealthy(m_root, QStringLiteral("yuny_1.1")));
}

QTEST_APPLESS_MAIN(UpdateRollbackTest)

#include "tst_updaterollback.moc"
