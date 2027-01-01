/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowMapTestSupport.h"

#include "../shared/FileDiskTestUtil.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileSessionTypes.h"
#include "gui/core/FileReveal.h"
#include "gui/core/TransferHistory.h"
#include "gui/widgets/TransferCenterWindow.h"

#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QTest>
#include <QTreeWidget>

using namespace deskflow::ipc;
using namespace deskflow::test::dropwindow;
using deskflow::gui::FileTransferController;
using deskflow::gui::TransferCenterWindow;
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

QPushButton *buttonWithText(const QWidget &window, const QString &text, bool visible)
{
  for (auto *button : window.findChildren<QPushButton *>()) {
    if (button->text() == text && button->isVisible() == visible) {
      return button;
    }
  }
  return nullptr;
}

} // namespace

class TransferCenterWindowTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  // init gives every test a history file of its own
  void init();

  void emptyHistory_showsTheNote_andNoList();
  void runningState_isShownAsInProgress();
  void failedEntry_getsARetryThatSendsTheSameFileAgain();
  void retry_isCoolingDown_andDisabledWithoutTheSource();
  void openFolder_showsTheFileSelected_whereTheSystemCan();
  void oldFormatCore_showsTheEmptyNote_only();
  void clearHistory_asksFirst_andForgetsOnYes();
  void sizeColumn_followsTheSizeOfTheFile();
  void failedEntry_showsTheWordOfTheResult_thenTheReason();
  void failedEntry_showsTheReasonAsTheNotificationDoes();

private:
  // the scratch folder of the history file and of the files that are sent
  deskflow::test::TestTempDir m_scratch{QStringLiteral("TransferCenterWindowTests")};
  QString m_filePath;
  int m_fileCount = 0;
  QString m_sourcePath;
  qint64 m_now = 1000LL * 24 * 60 * 60 * 1000;
};

void TransferCenterWindowTests::initTestCase()
{
  QVERIFY(m_scratch.isValid());
  m_filePath = m_scratch.filePath(QStringLiteral("transfer-history.json"));
  m_sourcePath = m_scratch.filePath(QStringLiteral("report.pdf"));
  QVERIFY(deskflow::test::writeFile(m_sourcePath, "report"));
}

void TransferCenterWindowTests::init()
{
  // what a test leaves in the file must not be read by the next one
  m_filePath = m_scratch.filePath(QStringLiteral("transfer-history-%1.json").arg(++m_fileCount));
}

void TransferCenterWindowTests::emptyHistory_showsTheNote_andNoList()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);

  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list);
  QVERIFY(!list->isVisible());
  QVERIFY(window.findChildren<QLabel *>().size() > 0);
  // nothing recorded, nothing to clear: the button is there but hidden
  QVERIFY(!buttonWithText(window, QStringLiteral("Clear History"), true));
  QVERIFY(buttonWithText(window, QStringLiteral("Clear History"), false) != nullptr);
}

void TransferCenterWindowTests::runningState_isShownAsInProgress()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);
  window.show();

  feedState(
      client, 7, TransferStates::Sending, 30, 100, QString(), QStringLiteral("a.txt"), QStringLiteral("pc1"),
      m_sourcePath, TransferStates::Sending
  );
  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list && list->isVisible());
  const QString row = list->topLevelItem(0)->text(0) + QLatin1Char('|') + list->topLevelItem(0)->text(1) +
                      QLatin1Char('|') + list->topLevelItem(0)->text(5);
  QVERIFY(row.contains(QStringLiteral("a.txt")));
  QVERIFY(row.contains(QStringLiteral("pc1")));
  QVERIFY(row.contains(QStringLiteral("In progress")));
  QVERIFY(!row.contains(QStringLiteral("Retry")));
}

void TransferCenterWindowTests::failedEntry_getsARetryThatSendsTheSameFileAgain()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);
  window.setClock([now = &m_now] { return *now; });
  window.show();

  feedState(
      client, 8, TransferStates::Sending, 0, 100, QString(), QStringLiteral("report.pdf"), QStringLiteral("pc1"),
      m_sourcePath, TransferStates::Sending
  );
  feedState(
      client, 8, TransferStates::Failed, 0, 100, TransferReasons::PeerGone, QStringLiteral("report.pdf"),
      QStringLiteral("pc1"), m_sourcePath, TransferStates::Sending
  );

  auto *retry = buttonWithText(window, QStringLiteral("Retry"), true);
  QVERIFY(retry);
  QCOMPARE(retry->text(), QStringLiteral("Retry"));
  QVERIFY(retry->isEnabled());

  retry->click();
  QCOMPARE(client.commandsNamed(Commands::FileSend).size(), 1);
  // the retry is an ordinary send of the same file to the same computer
  const FileSend sent = decodePayload<FileSend>(client.commandsNamed(Commands::FileSend).constFirst().second).value();
  QCOMPARE(sent.target, QStringLiteral("pc1"));
  QCOMPARE(sent.path, m_sourcePath);
  QVERIFY(history.entries().back().retried);

  // the rebuild of the list makes new buttons: inside the cooldown the second
  // click is not sent
  retry = buttonWithText(window, QStringLiteral("Retry"), true);
  QVERIFY(retry);
  retry->click();
  QCOMPARE(client.commandsNamed(Commands::FileSend).size(), 1);
  m_now += 3000;
  retry = buttonWithText(window, QStringLiteral("Retry"), true);
  QVERIFY(retry);
  retry->click();
  QCOMPARE(client.commandsNamed(Commands::FileSend).size(), 2);
}

void TransferCenterWindowTests::retry_isCoolingDown_andDisabledWithoutTheSource()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);
  window.setClock([now = &m_now] { return *now; });
  window.show();

  // a failure of a file that is gone: the retry has nothing to send
  const QString gone = m_scratch.filePath(QStringLiteral("vanished.txt"));
  feedState(
      client, 9, TransferStates::Sending, 0, 10, QString(), QStringLiteral("vanished.txt"), QStringLiteral("pc"), gone,
      TransferStates::Sending
  );
  feedState(
      client, 9, TransferStates::Failed, 0, 10, TransferReasons::PeerGone, QStringLiteral("vanished.txt"),
      QStringLiteral("pc"), gone, TransferStates::Sending
  );
  auto *retry = buttonWithText(window, QStringLiteral("Retry"), true);
  QVERIFY(retry);
  QVERIFY(!retry->isEnabled());
  QVERIFY(!retry->toolTip().isEmpty());
  QCOMPARE(client.commandsNamed(Commands::FileSend).size(), 0);
}

void TransferCenterWindowTests::oldFormatCore_showsTheEmptyNote_only()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);
  window.show();

  // a core of a version before the three names is heard, but nothing of it can
  // be recorded, so the window stays empty and offers nothing
  feedState(
      client, 11, TransferStates::Finished, 5, 5, QString(), QStringLiteral("old.txt"), QString(), QString(), QString()
  );
  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list && !list->isVisible());
  // the clear button is hidden while the list is empty; nothing else is offered
  for (auto *button : window.findChildren<QPushButton *>()) {
    QVERIFY(!button->isVisible());
  }
  QVERIFY(history.isEmpty());
}

void TransferCenterWindowTests::sizeColumn_followsTheSizeOfTheFile()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);

  // three files of very different sizes end on their own, each whole in one
  // state
  const qint64 kibi = 1024;
  const qint64 sizes[] = {512, kibi + kibi / 2, 3 * kibi * kibi, 2LL * kibi * kibi * kibi};
  const QString expected[] = {"512 B", "1.5 KiB", "3.0 MiB", "2.0 GiB"};
  for (quint32 id = 20; id < 20 + 4; ++id) {
    feedState(
        client, id, TransferStates::Finished, sizes[id - 20], sizes[id - 20], QString(), QStringLiteral("s.txt"),
        QStringLiteral("pc"), m_sourcePath, TransferStates::Sending
    );
  }
  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list);
  QCOMPARE(list->topLevelItemCount(), 4);
  for (int row = 0; row < 4; ++row) {
    QCOMPARE(list->topLevelItem(row)->text(3), expected[row]);
  }
}

void TransferCenterWindowTests::openFolder_showsTheFileSelected_whereTheSystemCan()
{
  // a file that is there gets the command of the system that selects it; the
  // path is one argument of its own, never part of a command line
  const auto command = deskflow::gui::revealCommand(m_sourcePath);
#if defined(Q_OS_WIN) || defined(Q_OS_MAC)
  QVERIFY2(command.has_value(), "a file that is there must have a command on this platform");
  QVERIFY(!command->program.isEmpty());
  QCOMPARE(command->arguments.size(), 2);
  QCOMPARE(command->arguments.last(), m_sourcePath);
  QVERIFY(command->arguments != QStringList{m_sourcePath});
#else
  // by design another system has no such command: the caller opens the folder
  // alone, without a selection
  QVERIFY(!command.has_value());
#endif

  // a file that is not there gets nothing: there is nothing to select
  QVERIFY(!deskflow::gui::revealCommand(m_scratch.filePath(QStringLiteral("never-written.txt"))).has_value());
}

void TransferCenterWindowTests::failedEntry_showsTheWordOfTheResult_thenTheReason()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);

  feedState(
      client, 30, TransferStates::Failed, 0, 10, TransferReasons::PeerGone, QStringLiteral("f.txt"),
      QStringLiteral("pc"), m_sourcePath, TransferStates::Sending
  );
  feedState(
      client, 31, TransferStates::Cancelled, 0, 10, QString(), QStringLiteral("c.txt"), QStringLiteral("pc"),
      m_sourcePath, TransferStates::Sending
  );
  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list);
  QCOMPARE(list->topLevelItemCount(), 2);
  // the word comes first, in the words of the window; the reason follows it
  const QString failed = list->topLevelItem(0)->text(5);
  QVERIFY2(failed.startsWith(TransferCenterWindow::tr("Failed")), qPrintable(failed));
  QVERIFY(failed.contains(QStringLiteral("The other computer disconnected")));
  // without a reason the word stands alone
  QCOMPARE(list->topLevelItem(1)->text(5), TransferCenterWindow::tr("Cancelled"));
}

void TransferCenterWindowTests::failedEntry_showsTheReasonAsTheNotificationDoes()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);

  // a paste that failed where the content was copied, and a word of a core to come
  const QStringList words = {deskflow::filetransfer::PasteReasons::Expired, QStringLiteral("mystery-word")};
  for (int i = 0; i < words.size(); ++i) {
    feedState(
        client, quint32(40 + i), TransferStates::Failed, 0, 10, words[i], QStringLiteral("p.txt"),
        QStringLiteral("pc"), m_sourcePath, TransferStates::Receiving
    );
  }
  auto *list = window.findChild<QTreeWidget *>();
  QVERIFY(list);
  QCOMPARE(list->topLevelItemCount(), 2);
  // the column says what the notification says, in so many words
  const QStringList expected = {
      QStringLiteral("%1: The copied content expired; copy it again on the other computer"),
      QStringLiteral("%1: Transfer failed"),
  };
  for (int i = 0; i < words.size(); ++i) {
    const auto column = list->topLevelItem(i)->text(5);
    QCOMPARE(column, expected[i].arg(TransferCenterWindow::tr("Failed")));
    // the code is not what the column shows
    QVERIFY2(!column.contains(words[i]), qPrintable(column));
  }
  // the reason that was stored stays the word, so the column can be read in any language
  QCOMPARE(history.entries().at(1).reason, QStringLiteral("mystery-word"));
}

void TransferCenterWindowTests::clearHistory_asksFirst_andForgetsOnYes()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TransferHistory history(m_filePath, [now = &m_now] { return *now; });
  history.attachToController(&controller);
  TransferCenterWindow window(&history, &controller);
  window.show();

  feedState(
      client, 12, TransferStates::Finished, 5, 5, QString(), QStringLiteral("x.txt"), QStringLiteral("pc"),
      m_sourcePath, TransferStates::Sending
  );
  QVERIFY(!history.isEmpty());
  auto *clear = buttonWithText(window, QStringLiteral("Clear History"), true);
  QVERIFY(clear);
  QCOMPARE(clear->text(), QStringLiteral("Clear History"));

  // the user says no: nothing is forgotten
  window.setConfirmClear([] { return false; });
  clear->click();
  QCOMPARE(history.entries().size(), 1);
  // the user says yes
  window.setConfirmClear([] { return true; });
  clear->click();
  QVERIFY(history.isEmpty());
  QVERIFY(window.findChild<QTreeWidget *>()->isHidden());
}

QTEST_MAIN(TransferCenterWindowTests)

#include "TransferCenterWindowTests.moc"
