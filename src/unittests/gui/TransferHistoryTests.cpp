/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowMapTestSupport.h"

#include "../shared/FileDiskTestUtil.h"
#include "common/IpcPayload.h"
#include "gui/core/TransferHistory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace deskflow::ipc;
using namespace deskflow::test::dropwindow;
using deskflow::gui::FileTransferController;
using deskflow::gui::TransferHistory;

namespace {

/**
 * @brief feedState hands one transfer state to the controller the way the core
 *        would, whole or without the three names, as the case asks.
 */
void feedState(
    RecordingClient &client, quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error,
    const QString &name, const QString &peer, const QString &path, const QString &role
)
{
  FileTransferState payload;
  payload.id = id;
  payload.state = state;
  payload.transferred = transferred;
  payload.size = size;
  payload.error = error;
  payload.name = name;
  payload.peer = peer;
  payload.path = path;
  payload.role = role;
  client.feed(Commands::FileTransferState, encodePayload(payload));
}

/// storedText is the history file as written on the disk.
QString storedText(const QString &filePath)
{
  QFile stored(filePath);
  if (!stored.open(QIODevice::ReadOnly)) {
    return QString();
  }
  return QString::fromUtf8(stored.readAll());
}

/// storedProgress is the number of bytes the file says one entry moved, or -1
/// when the file has no entry.
qint64 storedProgress(const QString &filePath)
{
  const auto document = QJsonDocument::fromJson(storedText(filePath).toUtf8());
  const auto entries = document.object().value(QStringLiteral("entries")).toArray();
  if (entries.isEmpty()) {
    return -1;
  }
  return static_cast<qint64>(entries.last().toObject().value(QStringLiteral("transferred")).toDouble());
}

} // namespace

class TransferHistoryTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  // init gives every test a history file of its own
  void init();

  void runningThenFinished_isOneEntryThatEnded();
  void stateWithoutTheThreeNames_isNotRecorded();
  void failedState_keepsTheReason_andFilesAnUnseenTransfer();
  void markUnfinishedInterrupted_retitlesRunningEntries();
  void entriesBeyondTwoHundred_areDroppedOldestFirst();
  void entriesOlderThanThirtyDays_areDropped();
  void saveThenLoad_isTheSameHistory();
  void corruptFile_isDiscardedAndRebuilt();
  void clear_forgetsEverythingAndEmptyTheFile();
  void markRetried_isStored();
  void pathUnderHome_isStoredWithAPlaceholder_andReadBackWhole();
  void pathOutsideHome_roundTripsAsIs();
  void attachToANewController_retitlesWhatRanAsInterrupted();
  void attachTheSameControllerAgain_leavesRunningTransfersAlone();
  void progressIsToldAtMostTwiceASecond();
  void progressThenEnd_isToldAndStoredAtOnce();

private:
  // the scratch folder of the history file
  deskflow::test::TestTempDir m_scratch{QStringLiteral("TransferHistoryTests")};
  QString m_filePath;
  int m_fileCount = 0;
  qint64 m_now = 1000LL * 24 * 60 * 60 * 1000;
};

void TransferHistoryTests::initTestCase()
{
  QVERIFY(m_scratch.isValid());
  m_filePath = m_scratch.filePath(QStringLiteral("transfer-history.json"));
}


void TransferHistoryTests::init()
{
  // what a test leaves in the file must not be read by the next one
  m_filePath = m_scratch.filePath(QStringLiteral("transfer-history-%1.json").arg(++m_fileCount));
}

void TransferHistoryTests::runningThenFinished_isOneEntryThatEnded()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);

  feedState(
      client, 7, TransferStates::Sending, 0, 100, QString(), QStringLiteral("a.txt"), QStringLiteral("pc1"),
      QStringLiteral("C:/tmp/a.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Running);
  QCOMPARE(history.entries().back().peer, QStringLiteral("pc1"));
  QCOMPARE(history.entries().back().path, QStringLiteral("C:/tmp/a.txt"));
  QCOMPARE(history.entries().back().role, TransferStates::Sending);
  const qint64 started = history.entries().back().startedMs;
  QCOMPARE(started, m_now);

  m_now += 5000;
  feedState(
      client, 7, TransferStates::Sending, 60, 100, QString(), QStringLiteral("a.txt"), QStringLiteral("pc1"),
      QStringLiteral("C:/tmp/a.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().transferred, qint64(60));

  feedState(
      client, 7, TransferStates::Finished, 100, 100, QString(), QStringLiteral("a.txt"), QStringLiteral("pc1"),
      QStringLiteral("C:/tmp/a.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Succeeded);
  QCOMPARE(history.entries().back().endedMs, m_now);
  QCOMPARE(history.entries().back().startedMs, started);
}

void TransferHistoryTests::stateWithoutTheThreeNames_isNotRecorded()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);

  // an old core tells none of the three: without them the transfer cannot be
  // told apart, so nothing is recorded
  feedState(client, 9, TransferStates::Sending, 1, 2, QString(), QString(), QString(), QString(), QString());
  feedState(
      client, 9, TransferStates::Finished, 2, 2, QString(), QStringLiteral("old.txt"), QString(), QString(), QString()
  );
  feedState(
      client, 10, TransferStates::Failed, 0, 0, TransferReasons::Disk, QString(), QStringLiteral("pc"), QString(),
      TransferStates::Receiving
  );
  QVERIFY(history.isEmpty());
}

void TransferHistoryTests::failedState_keepsTheReason_andFilesAnUnseenTransfer()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);

  // a failure that ran is closed with its reason
  feedState(
      client, 3, TransferStates::Sending, 0, 50, QString(), QStringLiteral("b.txt"), QStringLiteral("pc2"),
      QStringLiteral("C:/tmp/b.txt"), TransferStates::Sending
  );
  feedState(
      client, 3, TransferStates::Failed, 0, 50, TransferReasons::PeerGone, QStringLiteral("b.txt"),
      QStringLiteral("pc2"), QStringLiteral("C:/tmp/b.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Failed);
  QCOMPARE(history.entries().back().reason, TransferReasons::PeerGone);

  // a failure that was never seen running is whole in one state
  feedState(
      client, 4, TransferStates::Failed, 0, 0, TransferReasons::NoTarget, QStringLiteral("c.txt"),
      QStringLiteral("pc2"), QStringLiteral("C:/tmp/c.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 2);
  QCOMPARE(history.entries().back().result, TransferHistory::Failed);
  QCOMPARE(history.entries().back().reason, TransferReasons::NoTarget);
}

void TransferHistoryTests::markUnfinishedInterrupted_retitlesRunningEntries()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  feedState(
      client, 5, TransferStates::Sending, 0, 10, QString(), QStringLiteral("d.txt"), QStringLiteral("pc3"),
      QStringLiteral("C:/tmp/d.txt"), TransferStates::Sending
  );
  m_now += 1000;

  QCOMPARE(history.markUnfinishedInterrupted(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Interrupted);
  QCOMPARE(history.entries().back().endedMs, m_now);
  // an interrupted transfer stays in the list and can be sent again
  QCOMPARE(history.entries().back().path, QStringLiteral("C:/tmp/d.txt"));
  QCOMPARE(history.markUnfinishedInterrupted(), 0);
}

void TransferHistoryTests::entriesBeyondTwoHundred_areDroppedOldestFirst()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);

  for (quint32 id = 1; id <= 205; ++id) {
    feedState(
        client, id, TransferStates::Sending, 0, 10, QString(), QStringLiteral("f%1.txt").arg(id), QStringLiteral("pc"),
        QStringLiteral("C:/tmp/f%1.txt").arg(id), TransferStates::Sending
    );
    feedState(
        client, id, TransferStates::Finished, 10, 10, QString(), QStringLiteral("f%1.txt").arg(id),
        QStringLiteral("pc"), QStringLiteral("C:/tmp/f%1.txt").arg(id), TransferStates::Sending
    );
    m_now += 1000;
  }
  QCOMPARE(history.entries().size(), 200);
  // the oldest went first, the newest stayed
  QCOMPARE(history.entries().front().name, QStringLiteral("f6.txt"));
  QCOMPARE(history.entries().back().name, QStringLiteral("f205.txt"));
}

void TransferHistoryTests::entriesOlderThanThirtyDays_areDropped()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);

  feedState(
      client, 20, TransferStates::Finished, 5, 5, QString(), QStringLiteral("old.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/old.txt"), TransferStates::Sending
  );
  // a month goes by, then another transfer arrives and the old one is forgotten
  m_now += 31LL * 24 * 60 * 60 * 1000;
  feedState(
      client, 21, TransferStates::Finished, 5, 5, QString(), QStringLiteral("new.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/new.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().name, QStringLiteral("new.txt"));
}

void TransferHistoryTests::saveThenLoad_isTheSameHistory()
{
  {
    RecordingClient client;
    FileTransferController controller(&client);
    TransferHistory history(m_filePath, [now = &m_now] { return *now; });
    history.attachToController(&controller);
    feedState(
        client, 30, TransferStates::Sending, 0, 70, QString(), QStringLiteral("keep.txt"), QStringLiteral("pc9"),
        QStringLiteral("C:/tmp/keep.txt"), TransferStates::Sending
    );
    feedState(
        client, 30, TransferStates::Finished, 70, 70, QString(), QStringLiteral("keep.txt"), QStringLiteral("pc9"),
        QStringLiteral("C:/tmp/keep.txt"), TransferStates::Sending
    );
  }
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QCOMPARE(reopened.entries().size(), 1);
  QCOMPARE(reopened.entries().back().peer, QStringLiteral("pc9"));
  QCOMPARE(reopened.entries().back().path, QStringLiteral("C:/tmp/keep.txt"));
  QCOMPARE(reopened.entries().back().result, TransferHistory::Succeeded);
  // a reopened entry can still be told by its own number
  QVERIFY(reopened.entryOf(reopened.entries().back().id) != nullptr);
}

void TransferHistoryTests::corruptFile_isDiscardedAndRebuilt()
{
  QFile broken(m_filePath);
  QVERIFY(broken.open(QIODevice::WriteOnly));
  broken.write("{ this is not json");
  broken.close();

  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  QVERIFY(history.isEmpty());
  // the rebuilt history records and saves as before
  history.attachToController(&controller);
  feedState(
      client, 40, TransferStates::Finished, 5, 5, QString(), QStringLiteral("fresh.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/fresh.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QCOMPARE(reopened.entries().size(), 1);
}

void TransferHistoryTests::clear_forgetsEverythingAndEmptyTheFile()
{
  {
    RecordingClient client;
    FileTransferController controller(&client);
    TransferHistory history(m_filePath, [now = &m_now] { return *now; });
    history.attachToController(&controller);
    feedState(
        client, 50, TransferStates::Finished, 5, 5, QString(), QStringLiteral("gone.txt"), QStringLiteral("pc"),
        QStringLiteral("C:/tmp/gone.txt"), TransferStates::Sending
    );
    history.clear();
    QVERIFY(history.isEmpty());
  }
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QVERIFY(reopened.isEmpty());
}

void TransferHistoryTests::markRetried_isStored()
{
  quint64 id = 0;
  {
    RecordingClient client;
    FileTransferController controller(&client);
    TransferHistory history(m_filePath, [now = &m_now] { return *now; });
    history.attachToController(&controller);
    feedState(
        client, 60, TransferStates::Finished, 5, 5, QString(), QStringLiteral("again.txt"), QStringLiteral("pc"),
        QStringLiteral("C:/tmp/again.txt"), TransferStates::Sending
    );
    id = history.entries().back().id;
    history.markRetried(id);
  }
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QVERIFY(!reopened.entries().isEmpty());
  QVERIFY(reopened.entries().back().retried);
  QCOMPARE(reopened.entries().back().id, id);
}

void TransferHistoryTests::pathUnderHome_isStoredWithAPlaceholder_andReadBackWhole()
{
  const QString home = QDir::homePath();
  QVERIFY(!home.isEmpty());
  const QString path = QDir(home).filePath(QStringLiteral("transfer-history-test.txt"));
  QCOMPARE(QFileInfo(path).absolutePath(), QDir(home).absolutePath());
  {
    RecordingClient client;
    FileTransferController controller(&client);
    TransferHistory history(m_filePath, [now = &m_now] { return *now; });
    history.attachToController(&controller);
    feedState(
        client, 70, TransferStates::Finished, 5, 5, QString(), QStringLiteral("home.txt"), QStringLiteral("pc"),
        path, TransferStates::Sending
    );
  }
  // the file names no folder of the user account of this computer
  const QString text = storedText(m_filePath);
  QVERIFY(!text.isEmpty());
  QVERIFY(!text.contains(home));
  QVERIFY(text.contains(QStringLiteral("<home>")));

  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QCOMPARE(reopened.entries().size(), 1);
  QCOMPARE(reopened.entries().back().path, path);
}

void TransferHistoryTests::pathOutsideHome_roundTripsAsIs()
{
  const QString path = QStringLiteral("D:/shared/elsewhere/outside.txt");
  QVERIFY2(!QDir::homePath().isEmpty(), "the home folder must be known to tell the two apart");
  QVERIFY(!path.startsWith(QDir::homePath()));
  {
    RecordingClient client;
    FileTransferController controller(&client);
    TransferHistory history(m_filePath, [now = &m_now] { return *now; });
    history.attachToController(&controller);
    feedState(
        client, 71, TransferStates::Finished, 5, 5, QString(), QStringLiteral("outside.txt"),
        QStringLiteral("pc"), path, TransferStates::Sending
    );
  }
  // the place the user chose is kept whole
  QVERIFY(storedText(m_filePath).contains(QStringLiteral("D:/shared/elsewhere/outside.txt")));
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QCOMPARE(reopened.entries().size(), 1);
  QCOMPARE(reopened.entries().back().path, path);
}

void TransferHistoryTests::attachToANewController_retitlesWhatRanAsInterrupted()
{
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  int changes = 0;
  connect(&history, &TransferHistory::changed, [&changes] { ++changes; });
  {
    RecordingClient client;
    FileTransferController controller(&client);
    history.attachToController(&controller);
    feedState(
        client, 72, TransferStates::Sending, 0, 10, QString(), QStringLiteral("cut.txt"), QStringLiteral("pc"),
        QStringLiteral("C:/tmp/cut.txt"), TransferStates::Sending
    );
  }
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Running);

  // the core restarted while the transfer ran: a new controller takes over
  m_now += 1000;
  RecordingClient client;
  FileTransferController controller(&client);
  history.attachToController(&controller);
  QCOMPARE(history.entries().back().result, TransferHistory::Interrupted);
  QCOMPARE(history.entries().back().endedMs, m_now);
  QCOMPARE(changes, 2);
  // the file says the same
  TransferHistory reopened(m_filePath, [now = &m_now] { return *now; });
  QCOMPARE(reopened.entries().back().result, TransferHistory::Interrupted);

  // a state of the new core starts from its own numbers: it is not taken for
  // the interrupted transfer
  feedState(
      client, 72, TransferStates::Finished, 10, 10, QString(), QStringLiteral("new.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/new.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 2);
  QCOMPARE(history.entries().back().result, TransferHistory::Succeeded);
}

void TransferHistoryTests::attachTheSameControllerAgain_leavesRunningTransfersAlone()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  feedState(
      client, 73, TransferStates::Sending, 0, 10, QString(), QStringLiteral("same.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/same.txt"), TransferStates::Sending
  );
  m_now += 1000;

  // the same controller still reports: nothing ended, so nothing is retitled
  history.attachToController(&controller);
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Running);
  QCOMPARE(history.entries().back().endedMs, qint64(0));

  // its progress still finds the entry, and its end closes it
  feedState(
      client, 73, TransferStates::Finished, 10, 10, QString(), QStringLiteral("same.txt"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/same.txt"), TransferStates::Sending
  );
  QCOMPARE(history.entries().size(), 1);
  QCOMPARE(history.entries().back().result, TransferHistory::Succeeded);
}

void TransferHistoryTests::progressIsToldAtMostTwiceASecond()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  int changes = 0;
  connect(&history, &TransferHistory::changed, [&changes] { ++changes; });
  feedState(
      client, 80, TransferStates::Sending, 0, 1000, QString(), QStringLiteral("big.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/big.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 1);
  QCOMPARE(storedProgress(m_filePath), qint64(0));

  // the clock does not move: the row appeared when the transfer was recorded,
  // and that was the telling. Progress of the first half second is only
  // counted in memory; the window catches up half a second later
  feedState(
      client, 80, TransferStates::Sending, 100, 1000, QString(), QStringLiteral("big.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/big.bin"), TransferStates::Sending
  );
  feedState(
      client, 80, TransferStates::Sending, 200, 1000, QString(), QStringLiteral("big.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/big.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 1);
  QCOMPARE(storedProgress(m_filePath), qint64(0));
  QCOMPARE(history.entries().back().transferred, qint64(200));

  // a millisecond short of half a second still waits
  m_now += 499;
  feedState(
      client, 80, TransferStates::Sending, 300, 1000, QString(), QStringLiteral("big.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/big.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 1);
  // half a second after the row appeared the window and the file hear of it
  m_now += 1;
  feedState(
      client, 80, TransferStates::Sending, 400, 1000, QString(), QStringLiteral("big.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/big.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 2);
  QCOMPARE(storedProgress(m_filePath), qint64(400));
}

void TransferHistoryTests::progressThenEnd_isToldAndStoredAtOnce()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  int changes = 0;
  connect(&history, &TransferHistory::changed, [&changes] { ++changes; });
  feedState(
      client, 81, TransferStates::Sending, 0, 1000, QString(), QStringLiteral("end.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/end.bin"), TransferStates::Sending
  );
  feedState(
      client, 81, TransferStates::Sending, 500, 1000, QString(), QStringLiteral("end.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/end.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 1);
  QCOMPARE(storedProgress(m_filePath), qint64(0));

  // the end waits for no interval, and carries the final numbers
  feedState(
      client, 81, TransferStates::Finished, 1000, 1000, QString(), QStringLiteral("end.bin"), QStringLiteral("pc"),
      QStringLiteral("C:/tmp/end.bin"), TransferStates::Sending
  );
  QCOMPARE(changes, 2);
  QCOMPARE(storedProgress(m_filePath), qint64(1000));
  QCOMPARE(history.entries().back().transferred, qint64(1000));
  QCOMPARE(history.entries().back().result, TransferHistory::Succeeded);
}

QTEST_GUILESS_MAIN(TransferHistoryTests)

#include "TransferHistoryTests.moc"
