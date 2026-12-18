#include "DebugLog.h"

#include <QLoggingCategory>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QTest>

Q_LOGGING_CATEGORY(lcTestLog, "clipitto.test")

class TestDebugLog : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { clipitto::debuglog::stop(); }

    void writesTimestampedLinesAndStopsWhenAsked()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        QVERIFY(clipitto::debuglog::start(path));
        qCInfo(lcTestLog) << "first line";
        qCDebug(lcTestLog) << "second line";
        clipitto::debuglog::stop();
        qCInfo(lcTestLog) << "after stop";

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(text.contains(QLatin1String("clipitto.test: first line")));
        QVERIFY(text.contains(QLatin1String("clipitto.test: second line")));
        QVERIFY(!text.contains(QLatin1String("after stop")));
        // A time stamp first: 2026-11-10 12:00:00.123
        QVERIFY(QRegularExpression(QStringLiteral(R"(^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3} )")).match(text).hasMatch());
    }

    void startingAgainEmptiesTheFile()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        QVERIFY(clipitto::debuglog::start(path));
        qCInfo(lcTestLog) << "old run";
        QFile rotated(path + QLatin1String(".1"));
        QVERIFY(rotated.open(QIODevice::WriteOnly) && rotated.write("rotated in an old run\n") > 0);
        rotated.close();
        QVERIFY(clipitto::debuglog::start(path));
        qCInfo(lcTestLog) << "new run";
        clipitto::debuglog::stop();
        QVERIFY(!clipitto::debuglog::tail(path, 10000).contains("rotated in an old run"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        QVERIFY(!text.contains(QLatin1String("old run")));
        QVERIFY(text.contains(QLatin1String("new run")));
    }

    void rotatesAtTheLimitKeepingTheNewestLines()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        QVERIFY(clipitto::debuglog::start(path, 400));
        for (int i = 0; i < 200; ++i) {
            qCInfo(lcTestLog) << "a line of about this length" << i;
        }
        clipitto::debuglog::stop();
        QFile current(path);
        QVERIFY(current.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(current.readAll());
        QVERIFY(current.size() <= 400);
        QVERIFY2(text.contains(QLatin1String("this length 199")), "the newest line is in the current file");
        QVERIFY(QFile::exists(path + QLatin1String(".1"))); // one older part, no more
        QVERIFY(!QFile::exists(path + QLatin1String(".2")));
        current.close(); // Windows cannot delete a file that is open
        clipitto::debuglog::remove(path);
        QVERIFY(!QFile::exists(path) && !QFile::exists(path + QLatin1String(".1")));
    }

    void tailGivesTheNewestWholeLines()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        const auto write = [](const QString& name, const QByteArray& bytes) {
            QFile file(name);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QCOMPARE(clipitto::debuglog::tail(path, 100), QByteArray()); // no log
        QVERIFY(write(path, "three\nfour\n"));
        QVERIFY(write(path + QLatin1String(".1"), "one\ntwo\n"));
        QCOMPARE(clipitto::debuglog::tail(path, 100), QByteArray("one\ntwo\nthree\nfour\n"));
        QCOMPARE(clipitto::debuglog::tail(path, 16), QByteArray("two\nthree\nfour\n")); // cut inside "one"
        QCOMPARE(clipitto::debuglog::tail(path, 15), QByteArray("two\nthree\nfour\n")); // cut right after it
        QCOMPARE(clipitto::debuglog::tail(path, 7), QByteArray("four\n"));
        QCOMPARE(clipitto::debuglog::tail(path, 3), QByteArray());

        // Following it: only what was added, in whole lines; no value when the file got shorter (another log).
        qint64 end = -1;
        QCOMPARE(clipitto::debuglog::tail(path, 7, &end), QByteArray("four\n"));
        QCOMPARE(end, qint64(11)); // the size of the current file, whatever was cut
        QCOMPARE(clipitto::debuglog::readFrom(path, end, &end).value_or("NONE"), QByteArray());
        QCOMPARE(end, qint64(11));
        QFile more(path);
        QVERIFY(more.open(QIODevice::Append) && more.write("five\nsi") == 7);
        more.close();
        QCOMPARE(clipitto::debuglog::readFrom(path, end, &end).value_or("NONE"), QByteArray("five\n"));
        QCOMPARE(end, qint64(16)); // "si" waits for its line end
        QVERIFY(more.open(QIODevice::Append) && more.write("x\n") == 2);
        more.close();
        QCOMPARE(clipitto::debuglog::readFrom(path, end, &end).value_or("NONE"), QByteArray("six\n"));
        QVERIFY(write(path, "new\n"));
        QVERIFY(!clipitto::debuglog::readFrom(path, end, &end));
        QCOMPARE(clipitto::debuglog::readFrom(dir.filePath(QStringLiteral("none.log")), 0, &end).value_or("NONE"), QByteArray()); // no log: nothing new
        QVERIFY(!clipitto::debuglog::readFrom(dir.filePath(QStringLiteral("none.log")), 5, &end));

        // Reading while the log is written loses no line.
        QVERIFY(write(path, "three\nfour\n"));
        QVERIFY(clipitto::debuglog::start(path, 300));
        qint64 at = 0;
        QByteArray followed = clipitto::debuglog::tail(path, 600, &at);
        for (int i = 0; i < 3; ++i) {
            qCInfo(lcTestLog) << "followed" << i;
            followed += clipitto::debuglog::readFrom(path, at, &at).value_or("LOST");
        }
        QCOMPARE(followed.count("followed"), 3);
        QVERIFY(!followed.contains("LOST") && followed.endsWith("followed 2\n"));
        for (int i = 0; i < 50; ++i) {
            qCInfo(lcTestLog) << "line" << i;
            QVERIFY(clipitto::debuglog::tail(path, 600).trimmed().endsWith(QByteArray("line ") + QByteArray::number(i)));
        }
    }

    void doesNotChangeTheMessageFormatOfTheProcess()
    {
        // The time stamps are added by the handler itself: Qt's own pattern (QT_MESSAGE_PATTERN, the test runner's) is left alone.
        QTemporaryDir dir;
        QVERIFY(clipitto::debuglog::start(dir.filePath(QStringLiteral("debug.log"))));
        clipitto::debuglog::stop();
        QCOMPARE(qFormatLogMessage(QtInfoMsg, QMessageLogContext(), QStringLiteral("x")), QStringLiteral("x"));
    }

#if !defined(Q_OS_WIN)
    void isPrivateFromTheFirstMomentAndRefusesALink()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("debug.log"));
        QVERIFY(clipitto::debuglog::start(path));
        const QFileDevice::Permissions mode = QFile::permissions(path);
        clipitto::debuglog::stop();
        QCOMPARE(mode & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther | QFileDevice::WriteOther),
                 QFileDevice::Permissions());
        QVERIFY(mode & QFileDevice::ReadOwner);

        // A symbolic link at the path is not followed (it would overwrite the target).
        const QString target = dir.filePath(QStringLiteral("precious.txt"));
        QFile precious(target);
        QVERIFY(precious.open(QIODevice::WriteOnly));
        precious.write("keep me");
        precious.close();
        const QString link = dir.filePath(QStringLiteral("link.log"));
        QVERIFY(QFile::link(target, link));
        QVERIFY(!clipitto::debuglog::start(link));
        QVERIFY(precious.open(QIODevice::ReadOnly));
        QCOMPARE(precious.readAll(), QByteArray("keep me"));
    }
#endif

    void failsOnAFileThatCannotBeOpened()
    {
        QVERIFY(!clipitto::debuglog::start(QStringLiteral("/nonexistent-directory-for-test/debug.log")));
    }
};

QTEST_GUILESS_MAIN(TestDebugLog)
#include "tst_debuglog.moc"
