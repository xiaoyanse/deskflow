/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowMapTestSupport.h"

#include "../shared/FileDiskTestUtil.h"
#include "common/IpcPayload.h"
#include "gui/core/FileTransferController.h"
#include "gui/widgets/DropTargetArea.h"

#include <QStringList>
#include <QTest>

using namespace deskflow::ipc;
using namespace deskflow::test::dropwindow;
using deskflow::gui::DropWindow;
using deskflow::gui::FileTransferController;

namespace {

/**
 * @brief feedState hands one transfer state to the controller, whole: the
 * computer at the other end, the local file and the direction included.
 */
void feedState(
    RecordingClient &client, quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &name,
    const QString &peer, const QString &path, const QString &role
)
{
  FileTransferState payload;
  payload.id = id;
  payload.state = state;
  payload.transferred = transferred;
  payload.size = size;
  payload.name = name;
  payload.peer = peer;
  payload.path = path;
  payload.role = role;
  client.feed(Commands::FileTransferState, encodePayload(payload));
}

} // namespace

class DropWindowClaimTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void send_claimsItsOwnTransfer_whileAFileArrives();
  void send_ofAnotherPath_isNotClaimed();
  void statesWithoutFields_claimTheFirstReportAsBefore();
  void failedSend_showsTheReasonAsTheNotificationDoes();

private:
  // the scratch folder of the file that is dropped
  deskflow::test::TestTempDir m_scratch{QStringLiteral("DropWindowClaimTests")};
  QString m_filePath;
};

void DropWindowClaimTests::initTestCase()
{
  QVERIFY(m_scratch.isValid());
  m_filePath = m_scratch.filePath(QStringLiteral("报告.pdf"));
  QVERIFY(deskflow::test::writeFile(m_filePath, "report"));
}

/**
 * @brief startSend drops the file of the test on the window and sends it to \p target.
 */
static void startSend(DropWindow &window, const QString &target)
{
  auto *area = window.findChild<deskflow::gui::DropTargetArea *>();
  QVERIFY(area);
  QMetaObject::invokeMethod(area, "sendRequested", Q_ARG(QString, target));
}

void DropWindowClaimTests::send_claimsItsOwnTransfer_whileAFileArrives()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  window.showAt(QPoint(300, 300));
  window.acceptPath(m_filePath);
  startSend(window, kHost);
  QVERIFY(!window.isVisible());

  // A file arrives at this computer before the send reported anything. It is
  // not the transfer this window started: the window must keep waiting, or it
  // would follow the wrong file from here on.
  feedState(
      client, 9, TransferStates::Receiving, 1, 10, QStringLiteral("other.txt"), kHost,
      QStringLiteral("D:/downloads/other.txt"), TransferStates::Receiving
  );
  QVERIFY(!labelTexts(window).contains(TransferStates::Receiving));

  // The send reports: this one is the transfer of the window, and its
  // progress shows.
  feedState(
      client, 7, TransferStates::Sending, 5, 10, QStringLiteral("报告.pdf"), kHost, m_filePath, TransferStates::Sending
  );
  QVERIFY(labelTexts(window).contains(TransferStates::Sending));

  // Reports of the file that arrives go on, and the window ignores them.
  feedState(
      client, 9, TransferStates::Receiving, 8, 10, QStringLiteral("other.txt"), kHost,
      QStringLiteral("D:/downloads/other.txt"), TransferStates::Receiving
  );
  QVERIFY(!labelTexts(window).contains(QStringLiteral("receiving")));

  feedState(
      client, 7, TransferStates::Finished, 10, 10, QStringLiteral("报告.pdf"), kHost, m_filePath,
      TransferStates::Sending
  );
  QVERIFY(labelTexts(window).contains(TransferStates::Finished));
}

void DropWindowClaimTests::send_ofAnotherPath_isNotClaimed()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  window.showAt(QPoint(300, 300));
  window.acceptPath(m_filePath);
  startSend(window, kHost);

  // A send of another file to the same computer is not the send of this
  // window, though it runs at the same time.
  feedState(
      client, 4, TransferStates::Sending, 1, 10, QStringLiteral("other.txt"), kHost,
      QStringLiteral("C:/other/other.txt"), TransferStates::Sending
  );
  QVERIFY(!labelTexts(window).contains(TransferStates::Sending));

  feedState(
      client, 7, TransferStates::Sending, 5, 10, QStringLiteral("报告.pdf"), kHost, m_filePath, TransferStates::Sending
  );
  QVERIFY(labelTexts(window).contains(TransferStates::Sending));
}

void DropWindowClaimTests::statesWithoutFields_claimTheFirstReportAsBefore()
{
  // A core of a version before peer, path and role tells nothing of either:
  // the first report after a send is taken, as it always was.
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  window.showAt(QPoint(300, 300));
  window.acceptPath(m_filePath);
  startSend(window, kHost);

  feedState(client, 5, TransferStates::Sending, 2, 10, QString(), QString(), QString(), QString());
  QVERIFY(labelTexts(window).contains(TransferStates::Sending));

  feedState(client, 5, TransferStates::Finished, 10, 10, QString(), QString(), QString(), QString());
  QVERIFY(labelTexts(window).contains(TransferStates::Finished));
}

void DropWindowClaimTests::failedSend_showsTheReasonAsTheNotificationDoes()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  window.showAt(QPoint(300, 300));
  window.acceptPath(m_filePath);
  startSend(window, kHost);
  feedState(
      client, 7, TransferStates::Sending, 5, 10, QStringLiteral("报告.pdf"), kHost, m_filePath, TransferStates::Sending
  );

  // The send fails with a word the window does not know: the label says what
  // the notification would say, and never the code.
  FileTransferState payload;
  payload.id = 7;
  payload.state = TransferStates::Failed;
  payload.transferred = 5;
  payload.size = 10;
  payload.error = QStringLiteral("mystery-word");
  payload.peer = kHost;
  payload.path = m_filePath;
  payload.role = TransferStates::Sending;
  client.feed(Commands::FileTransferState, encodePayload(payload));

  const auto labels = labelTexts(window);
  QVERIFY(labels.contains(QStringLiteral("%1: Transfer failed").arg(TransferStates::Failed)));
  const auto shown = labels.join(QLatin1Char(' '));
  QVERIFY2(!shown.contains(payload.error), qPrintable(shown));
}

QTEST_MAIN(DropWindowClaimTests)

#include "DropWindowClaimTests.moc"
