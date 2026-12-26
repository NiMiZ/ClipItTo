#include "SyntheticPaste.h"

#include <QTest>

#include <vector>

#include <windows.h>

using clipitto::PasteKeys;

// The keys ClipItTo sends, as Windows passes them on. A low-level hook takes them out before any window gets them.
class TestWinPasteKeys : public QObject {
    Q_OBJECT

private:
    struct Key {
        DWORD vk;
        DWORD scan;
        bool extended;
        bool up;
    };
    static inline std::vector<Key> s_seen;

    static LRESULT CALLBACK takeKeys(int code, WPARAM w, LPARAM l)
    {
        const auto* key = reinterpret_cast<const KBDLLHOOKSTRUCT*>(l);
        if (code != HC_ACTION || !(key->flags & LLKHF_INJECTED)) {
            return CallNextHookEx(nullptr, code, w, l);
        }
        s_seen.push_back({key->vkCode, key->scanCode, (key->flags & LLKHF_EXTENDED) != 0, (key->flags & LLKHF_UP) != 0});
        return 1;
    }

    HHOOK m_hook = nullptr;

private slots:
    void init()
    {
        s_seen.clear();
        m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, takeKeys, GetModuleHandleW(nullptr), 0);
        QVERIFY(m_hook);
    }

    void cleanup() { UnhookWindowsHookEx(m_hook); }

    // Web pages and Electron programs (the terminal in the Claude app) know Ctrl+V on a Hebrew or Russian keyboard only by
    // the key's place, which they take from the scan code. Without one, the password was not pasted there.
    void everyKeyHasItsScanCode_data()
    {
        QTest::addColumn<int>("keys");
        QTest::addColumn<int>("scan");
        QTest::addColumn<bool>("extended");
        QTest::newRow("Ctrl+V") << int(PasteKeys::CtrlV) << 0x2F << false;
        QTest::newRow("Ctrl+Shift+V") << int(PasteKeys::CtrlShiftV) << 0x2F << false;
        QTest::newRow("Shift+Insert") << int(PasteKeys::ShiftInsert) << 0x52 << true;
    }

    void everyKeyHasItsScanCode()
    {
        QFETCH(int, keys);
        QFETCH(int, scan);
        QFETCH(bool, extended);
        const size_t count = PasteKeys(keys) == PasteKeys::CtrlShiftV ? 6 : 4;
        if (!clipitto::pasteWithSyntheticKeys(PasteKeys(keys))) {
            QSKIP("this session takes no synthetic keys (a locked screen or a service)");
        }
        QVERIFY(QTest::qWaitFor([count] { return s_seen.size() >= count; }, 3000));
        QCOMPARE(s_seen.size(), count);
        for (const Key& key : s_seen) {
            QVERIFY2(key.scan != 0, qPrintable(QStringLiteral("key %1 has no scan code").arg(key.vk)));
        }
        const Key& pressed = s_seen.at(count / 2 - 1);
        QVERIFY(!pressed.up);
        QCOMPARE(int(pressed.scan), scan);
        QCOMPARE(pressed.extended, extended);
        QVERIFY(s_seen.back().up); // no modifier stays down
    }

    void theCopyKeysHaveThemToo()
    {
        if (!clipitto::copyWithSyntheticKeys()) {
            QSKIP("this session takes no synthetic keys (a locked screen or a service)");
        }
        QVERIFY(QTest::qWaitFor([] { return s_seen.size() >= 4; }, 3000));
        QCOMPARE(int(s_seen.at(0).scan), 0x1D);
        QCOMPARE(int(s_seen.at(1).scan), 0x2E);
    }
};

QTEST_MAIN(TestWinPasteKeys)
#include "tst_winpastekeys.moc"
