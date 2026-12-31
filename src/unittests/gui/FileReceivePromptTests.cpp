/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FileReceivePromptTestHelpers.h"
#include "gui/dialogs/FileReceivePromptDialog.h"

#include "common/Settings.h"
#include "gui/MainWindow.h"
#include "gui/core/FileTransferController.h"

#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::FileReceivePromptDialog;
using deskflow::gui::FileTransferController;
using deskflow::gui::test::feed;
using deskflow::gui::test::kCloseDelayMs;
using deskflow::gui::test::kNameA;
using deskflow::gui::test::kNameB;
using deskflow::gui::test::requestArgument;
using deskflow::gui::test::requestWithSourceArgument;
using deskflow::gui::test::resolvedArgument;

const QString kSource = QStringLiteral("studio");

void freezeCountdown(FileReceivePromptDialog &prompt)
{
  // the tests move the countdown themselves, so the real timer must not race them
  auto *timer = prompt.findChild<QTimer *>();
  QVERIFY(timer != nullptr);
  timer->stop();
}

QList<FileReceivePromptDialog *> livePrompts(MainWindow &window)
{
  QList<FileReceivePromptDialog *> prompts;
  for (auto *prompt : window.findChildren<FileReceivePromptDialog *>()) {
    if (prompt->isVisible()) {
      prompts.append(prompt);
    }
  }
  return prompts;
}

} // namespace

class FileReceivePromptTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();

  // dialog
  void prompt_showsSourceNameAndSize();
  void prompt_withoutSource_hidesTheSourceRow();
  void prompt_showsTheNameAsPlainSafeText();
  void prompt_displayName_replacesSeparatorsAndKeepsReadableText();
  void prompt_isTopmostAndNonModalAndDoesNotActivate();
  void prompt_acceptButton_answersAccept();
  void prompt_declineButton_answersDecline();
  void prompt_closedWithoutAnswer_declines();
  void prompt_countdown_runsOutToDecline();
  void prompt_cancelled_showsTheReasonThenCloses();
  void prompt_timedOut_showsTheReasonThenCloses();
  void prompt_answeredByCore_closesAtOnce();
  void prompt_afterAnAnswer_ignoresTheCountdownAndTheCore();

  // main window
  void mainWindow_showsOnePromptAtATime();
  void mainWindow_showsTheSourceWhenTheRequestHasOne();
};

void FileReceivePromptTests::init()
{
  // no window of an earlier test is left behind, and every dialog starts unseen
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void FileReceivePromptTests::prompt_showsSourceNameAndSize()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  prompt.show();

  QCOMPARE(prompt.id(), 7u);
  QCOMPARE(prompt.secondsLeft(), ReceiveAskTimeoutSeconds);
  QCOMPARE(ReceiveAskTimeoutSeconds, 20); // the value the core counts on
  QCOMPARE(prompt.resolution(), QString());

  auto *source = prompt.findChild<QLabel *>(QStringLiteral("sourceLabel"));
  auto *name = prompt.findChild<QLabel *>(QStringLiteral("fileLabel"));
  auto *size = prompt.findChild<QLabel *>(QStringLiteral("sizeLabel"));
  QVERIFY(source != nullptr);
  QVERIFY(name != nullptr);
  QVERIFY(size != nullptr);
  QVERIFY(source->isVisible());
  QVERIFY2(source->text().contains(kSource), qPrintable(source->text())); // shown, with a lead-in
  QCOMPARE(name->text(), kNameA);
  QCOMPARE(size->text(), QLocale::system().formattedDataSize(2048.0));
}

void FileReceivePromptTests::prompt_withoutSource_hidesTheSourceRow()
{
  FileReceivePromptDialog prompt(7, QString(), kNameA, 2048, nullptr);
  prompt.show();

  auto *source = prompt.findChild<QLabel *>(QStringLiteral("sourceLabel"));
  QVERIFY(source != nullptr);
  QVERIFY(!source->isVisible());
}

void FileReceivePromptTests::prompt_showsTheNameAsPlainSafeText()
{
  // a name from the core is shown as it is, never as markup, and never with
  // characters that rewrite what the user reads
  const QString name = QStringLiteral("<b>invoice</b>\u202Ecod.exe\n");
  FileReceivePromptDialog prompt(7, kSource, name, 2048, nullptr);
  prompt.show();

  auto *label = prompt.findChild<QLabel *>(QStringLiteral("fileLabel"));
  QVERIFY(label != nullptr);
  QCOMPARE(label->textFormat(), Qt::PlainText);
  QCOMPARE(label->text(), QStringLiteral("<b>invoice</b>_cod.exe_"));

  QCOMPARE(FileReceivePromptDialog::displayName(QString(300, QChar('x'))).size(), 200);
  QCOMPARE(FileReceivePromptDialog::displayName(QString()), QString());
}

void FileReceivePromptTests::prompt_displayName_replacesSeparatorsAndKeepsReadableText()
{
  const auto shown = [](const QString &name) { return FileReceivePromptDialog::displayName(name); };

  // the Unicode line and paragraph separators break the line like a newline does
  QCOMPARE(shown(QStringLiteral("a\u2028b\u2029c\u202Ed\te")), QStringLiteral("a_b_c_d_e"));

  // ordinary text is shown as it is
  const QString readable = QStringLiteral("\u62A5\u8868 2026 \U0001F600.txt");
  QCOMPARE(shown(readable), readable);
}

void FileReceivePromptTests::prompt_isTopmostAndNonModalAndDoesNotActivate()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);

  QVERIFY(prompt.windowFlags().testFlag(Qt::WindowStaysOnTopHint));
  QVERIFY(!prompt.isModal());
  QVERIFY(prompt.testAttribute(Qt::WA_ShowWithoutActivating));
  QCOMPARE(prompt.secondsLeft(), 20); // the default the core counts as well
}

void FileReceivePromptTests::prompt_acceptButton_answersAccept()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.show();

  auto *button = prompt.findChild<QPushButton *>(QStringLiteral("acceptButton"));
  QVERIFY(button != nullptr);
  button->click();

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).value<quint32>(), 7u);
  QCOMPARE(spy.first().at(1).toBool(), true);
  QVERIFY(!prompt.isVisible());
}

void FileReceivePromptTests::prompt_declineButton_answersDecline()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.show();

  auto *button = prompt.findChild<QPushButton *>(QStringLiteral("declineButton"));
  QVERIFY(button != nullptr);
  button->click();

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(0).value<quint32>(), 7u);
  QCOMPARE(spy.first().at(1).toBool(), false);
  QVERIFY(!prompt.isVisible());
}

void FileReceivePromptTests::prompt_closedWithoutAnswer_declines()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.show();

  prompt.close();

  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(1).toBool(), false);
  QVERIFY(!prompt.isVisible());

  prompt.reject(); // a second close, as from the escape key, is not a second answer
  QCOMPARE(spy.size(), 1);
}

void FileReceivePromptTests::prompt_countdown_runsOutToDecline()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.show();
  freezeCountdown(prompt);

  for (int tick = 1; tick < ReceiveAskTimeoutSeconds; tick++) {
    QVERIFY(QMetaObject::invokeMethod(&prompt, "tick"));
    QCOMPARE(prompt.secondsLeft(), ReceiveAskTimeoutSeconds - tick);
  }
  QCOMPARE(spy.size(), 0);

  QVERIFY(QMetaObject::invokeMethod(&prompt, "tick"));
  QCOMPARE(prompt.secondsLeft(), 0);
  QCOMPARE(spy.size(), 1);
  QCOMPARE(spy.first().at(1).toBool(), false);
  QVERIFY(!prompt.isVisible());
}

void FileReceivePromptTests::prompt_cancelled_showsTheReasonThenCloses()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.setCloseDelayMs(kCloseDelayMs);
  prompt.show();
  freezeCountdown(prompt);

  prompt.resolve(ReceiveResolutionReasons::Cancelled);

  QCOMPARE(prompt.resolution(), ReceiveResolutionReasons::Cancelled);
  QVERIFY(prompt.isVisible()); // the reason stays readable for a moment
  auto *label = prompt.findChild<QLabel *>(QStringLiteral("countdownLabel"));
  QVERIFY(label != nullptr);
  QVERIFY(!label->text().isEmpty());
  QVERIFY(!label->text().contains(ReceiveResolutionReasons::Cancelled)); // a sentence, not the word
  QCOMPARE(spy.size(), 0);                                               // the core ended it: nothing is sent back

  QTRY_VERIFY_WITH_TIMEOUT(!prompt.isVisible(), 5000);
}

void FileReceivePromptTests::prompt_timedOut_showsTheReasonThenCloses()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.setCloseDelayMs(kCloseDelayMs);
  prompt.show();
  freezeCountdown(prompt);

  prompt.resolve(ReceiveResolutionReasons::TimedOut);

  QCOMPARE(prompt.resolution(), ReceiveResolutionReasons::TimedOut);
  QVERIFY(prompt.isVisible());
  QTRY_VERIFY_WITH_TIMEOUT(!prompt.isVisible(), 5000);
  QCOMPARE(spy.size(), 0); // not answered twice: the core already declined it
}

void FileReceivePromptTests::prompt_answeredByCore_closesAtOnce()
{
  const QStringList answerReasons = {ReceiveResolutionReasons::Accepted, ReceiveResolutionReasons::Declined};
  for (const auto &reason : answerReasons) {
    FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
    QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
    prompt.setCloseDelayMs(kCloseDelayMs);
    prompt.show();

    prompt.resolve(reason);

    QCOMPARE(prompt.resolution(), reason);
    QVERIFY(!prompt.isVisible()); // nothing left to read: the user answered
    QCOMPARE(spy.size(), 0);
  }
}

void FileReceivePromptTests::prompt_afterAnAnswer_ignoresTheCountdownAndTheCore()
{
  FileReceivePromptDialog prompt(7, kSource, kNameA, 2048, nullptr);
  QSignalSpy spy(&prompt, &FileReceivePromptDialog::answered);
  prompt.show();

  auto *button = prompt.findChild<QPushButton *>(QStringLiteral("acceptButton"));
  QVERIFY(button != nullptr);
  button->click();
  for (int tick = 0; tick < ReceiveAskTimeoutSeconds; tick++) {
    QVERIFY(QMetaObject::invokeMethod(&prompt, "tick"));
  }
  prompt.resolve(ReceiveResolutionReasons::Cancelled);

  QCOMPARE(spy.size(), 1);
  QVERIFY(!prompt.isVisible());
}

void FileReceivePromptTests::mainWindow_showsOnePromptAtATime()
{
  // the main window must not write into the real user configuration during a test
  Settings::setSettingsFile(QStringLiteral("tmp/test/Deskflow.conf"));
  Settings::setStateFile(QStringLiteral("tmp/test/Deskflow.state"));
  Settings::restoreDefaultSettings();
  // keep the certificate generation path out of the test
  Settings::setValue(Settings::Security::TlsEnabled, false);
  MainWindow window;
  auto *controller = window.findChild<FileTransferController *>();
  QVERIFY(controller != nullptr);

  feed(*controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(*controller, Commands::FileReceiveRequest, requestArgument(2, kNameB));
  feed(*controller, Commands::FileReceiveRequest, requestArgument(3, kNameA));
  auto prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->id(), 1u);

  // the end of a request waiting behind the prompt leaves the prompt alone
  feed(*controller, Commands::FileReceiveResolved, resolvedArgument(2, ReceiveResolutionReasons::Cancelled));
  prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->id(), 1u);

  auto *accept = prompts.first()->findChild<QPushButton *>(QStringLiteral("acceptButton"));
  QVERIFY(accept != nullptr);
  accept->click();
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->id(), 3u);

  feed(*controller, Commands::FileReceiveResolved, resolvedArgument(3, ReceiveResolutionReasons::TimedOut));
  prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->resolution(), ReceiveResolutionReasons::TimedOut);
  QTRY_COMPARE_WITH_TIMEOUT(livePrompts(window).size(), 0, 8000);
}

void FileReceivePromptTests::mainWindow_showsTheSourceWhenTheRequestHasOne()
{
  Settings::setSettingsFile(QStringLiteral("tmp/test/Deskflow.conf"));
  Settings::setStateFile(QStringLiteral("tmp/test/Deskflow.state"));
  Settings::restoreDefaultSettings();
  Settings::setValue(Settings::Security::TlsEnabled, false);
  MainWindow window;
  auto *controller = window.findChild<FileTransferController *>();
  QVERIFY(controller != nullptr);

  // the first request names no source, the one behind it does
  feed(*controller, Commands::FileReceiveRequest, requestArgument(1, kNameA));
  feed(*controller, Commands::FileReceiveRequest, requestWithSourceArgument(2, kNameB, kSource));
  auto prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->id(), 1u);
  auto *source = prompts.first()->findChild<QLabel *>(QStringLiteral("sourceLabel"));
  QVERIFY(source != nullptr);
  QVERIFY(!source->isVisible());

  feed(*controller, Commands::FileReceiveResolved, resolvedArgument(1, ReceiveResolutionReasons::Declined));
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  prompts = livePrompts(window);
  QCOMPARE(prompts.size(), 1);
  QCOMPARE(prompts.first()->id(), 2u);
  source = prompts.first()->findChild<QLabel *>(QStringLiteral("sourceLabel"));
  QVERIFY(source != nullptr);
  QVERIFY(source->isVisible());
  QVERIFY2(source->text().contains(kSource), qPrintable(source->text()));
}

QTEST_MAIN(FileReceivePromptTests)

#include "FileReceivePromptTests.moc"
