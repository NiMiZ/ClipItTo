#include <QtTest>

#include "CopySound.h"

class TstCopySound : public QObject {
    Q_OBJECT
private slots:
    void soundIsEmbeddedWav()
    {
        const QByteArray& bytes = clipitto::ui::copySoundBytes();
        QVERIFY(bytes.size() > 12);
        QCOMPARE(bytes.left(4), QByteArray("RIFF"));
        QCOMPARE(bytes.mid(8, 4), QByteArray("WAVE"));
    }
};

QTEST_MAIN(TstCopySound)
#include "tst_copysound.moc"
