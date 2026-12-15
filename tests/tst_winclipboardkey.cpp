// Turning Windows' own Win+V off and on again, in a registry key of the test's own (never Explorer's).
#include "WindowsClipboardKey.h"

#include <QSettings>
#include <QTest>

using clipitto::WindowsClipboardKey;

class TestWinClipboardKey : public QObject {
    Q_OBJECT

    const QString m_root = QStringLiteral("Software\\ClipItToTest-%1").arg(QCoreApplication::applicationPid());
    WindowsClipboardKey key() const { return WindowsClipboardKey(m_root + QStringLiteral("\\Explorer"), m_root + QStringLiteral("\\Own")); }
    QSettings settings(const QString& sub) const
    {
        return QSettings(QStringLiteral("HKEY_CURRENT_USER\\%1\\%2").arg(m_root, sub), QSettings::NativeFormat);
    }
    QVariant letters() const { return settings(QStringLiteral("Explorer")).value(QStringLiteral("DisabledHotkeys")); }
    void setLetters(const QString& value) const
    {
        settings(QStringLiteral("Explorer")).setValue(QStringLiteral("DisabledHotkeys"), value);
    }

private slots:
    void cleanup()
    {
        QSettings(QStringLiteral("HKEY_CURRENT_USER\\") + m_root, QSettings::NativeFormat).clear();
    }

    void offAndOnLeavesNothingBehind()
    {
        auto k = key();
        QVERIFY(!k.isOff());
        QVERIFY(k.turnBackOn()); // nothing to undo
        QVERIFY(k.turnOff());
        QVERIFY(k.isOff());
        QCOMPARE(letters().toString(), QStringLiteral("V"));
        QVERIFY(k.turnOff()); // again: no second V
        QCOMPARE(letters().toString(), QStringLiteral("V"));
        QVERIFY(k.turnBackOn());
        QVERIFY(!k.isOff());
        QVERIFY(!letters().isValid());
        QVERIFY(!settings(QStringLiteral("Own")).contains(QStringLiteral("WinVTurnedOff")));
    }

    void otherLettersStay()
    {
        setLetters(QStringLiteral("EX"));
        auto k = key();
        QVERIFY(k.turnOff());
        QCOMPARE(letters().toString(), QStringLiteral("EXV"));
        QVERIFY(k.turnBackOn());
        QCOMPARE(letters().toString(), QStringLiteral("EX"));
    }

    void aVTheUserPutThereIsNotRemoved()
    {
        setLetters(QStringLiteral("v"));
        auto k = key();
        QVERIFY(k.turnOff());
        QVERIFY(k.turnBackOn());
        QCOMPARE(letters().toString(), QStringLiteral("v"));
    }
};

QTEST_GUILESS_MAIN(TestWinClipboardKey)
#include "tst_winclipboardkey.moc"
