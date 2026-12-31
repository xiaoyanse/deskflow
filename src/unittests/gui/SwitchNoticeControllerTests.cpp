/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/SwitchNoticeController.h"
#include "gui/widgets/SwitchNoticeWidget.h"

#include "common/Settings.h"
#include "common/SwitchNoticePayload.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QMetaObject>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTest>
#include <QTimer>

namespace {

namespace payload = deskflow::ipc;
using deskflow::gui::SwitchNoticeController;
using deskflow::gui::SwitchNoticeWidget;
using deskflow::gui::ipc::CoreIpcClient;

constexpr int kFadeMs = 50;

/**
 * @brief RecordingClient lets a test feed core messages into the controller without a pipe.
 */
class RecordingClient : public CoreIpcClient
{
public:
  void feed(const QString &command, const QString &argument)
  {
    Q_EMIT commandReceived(command, argument);
  }

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    Q_UNUSED(command)
    Q_UNUSED(argument)
  }
};

/**
 * @brief SoundSink counts the notice sounds instead of beeping.
 */
class SoundSink
{
public:
  int count = 0;

  SwitchNoticeController::SoundAction action()
  {
    return [this] { ++count; };
  }
};

void feedNotice(RecordingClient &client, const QString &computer)
{
  client.feed(payload::SwitchNoticeCommand, payload::encodePayload(payload::SwitchNotice{computer}));
}

void setNoticeEnabled(bool enabled)
{
  Settings::setValue(Settings::Gui::SwitchNoticeEnabled, enabled);
}

/**
 * @brief fireTimer ends the hold time at once; the real timer is left running.
 */
void fireHoldTimer(SwitchNoticeWidget &widget)
{
  auto *timer = widget.findChild<QTimer *>(QStringLiteral("switchNoticeHold"));
  QVERIFY(timer);
  QVERIFY(timer->isActive());
  QVERIFY(QMetaObject::invokeMethod(timer, "timeout"));
}

void endFade(SwitchNoticeWidget &widget)
{
  auto *fade = widget.findChild<QPropertyAnimation *>(QStringLiteral("switchNoticeFade"));
  QVERIFY(fade);
  // a fade that ran its course is stopped first; stop() alone raises no finished signal
  fade->stop();
  QVERIFY(QMetaObject::invokeMethod(fade, "finished"));
}

} // namespace

class SwitchNoticeControllerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();

  void settingOff_showsNothing();
  void settingOn_showsTheComputerName();
  void showNameOff_showsGeneralTextWithoutTheName();
  void invalidNotice_showsNothing();
  void otherCommands_showNothing();
  void widget_isFramelessOnTopAndDoesNotActivate();
  void holdTime_comesFromTheSettingAndIsBounded();
  void secondNotice_replacesTheOneShown();
  void noticeWhileFading_isShownFullyAgain();
  void holdTimeOver_fadesAndThenHides();
  void soundOff_playsNothing();
  void soundOn_playsPerNotice();
  void attach_keepsOneControllerForTheLastClient();
  void attach_endsTheNoticeOfTheLastClient();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void SwitchNoticeControllerTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 10);
  Settings::setValue(Settings::Gui::SwitchNoticeSound, false);
  Settings::setValue(Settings::Gui::SwitchNoticeShowName, true);
  setNoticeEnabled(true);
}

void SwitchNoticeControllerTests::settingOff_showsNothing()
{
  setNoticeEnabled(false);
  RecordingClient client;
  SwitchNoticeController controller(&client);

  feedNotice(client, QStringLiteral("laptop"));

  QVERIFY(!controller.noticeWidget());
}

void SwitchNoticeControllerTests::settingOn_showsTheComputerName()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);
  QStringList shown;
  connect(&controller, &SwitchNoticeController::noticeShown, &controller, [&shown](const QString &text) {
    shown << text;
  });

  feedNotice(client, QStringLiteral("书房电脑"));

  QVERIFY(controller.noticeWidget());
  QVERIFY(controller.noticeWidget()->isNoticeVisible());
  QCOMPARE(controller.noticeWidget()->text(), QStringLiteral("Switched to 书房电脑"));
  QCOMPARE(shown, QStringList{"Switched to 书房电脑"});
}

void SwitchNoticeControllerTests::showNameOff_showsGeneralTextWithoutTheName()
{
  Settings::setValue(Settings::Gui::SwitchNoticeShowName, false);
  RecordingClient client;
  SwitchNoticeController controller(&client);

  feedNotice(client, QStringLiteral("laptop"));

  QVERIFY(controller.noticeWidget());
  QVERIFY(controller.noticeWidget()->isNoticeVisible());
  QCOMPARE(controller.noticeWidget()->text(), controller.tr("Switched computer"));
}

void SwitchNoticeControllerTests::invalidNotice_showsNothing()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);

  client.feed(payload::SwitchNoticeCommand, QString());
  client.feed(payload::SwitchNoticeCommand, QStringLiteral("AAAA"));

  QVERIFY(!controller.noticeWidget());
}

void SwitchNoticeControllerTests::otherCommands_showNothing()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);

  client.feed(QStringLiteral("connectionState"), QStringLiteral("connected"));
  client.feed(QStringLiteral("connectedClients"), QStringLiteral("laptop"));

  QVERIFY(!controller.noticeWidget());
}

void SwitchNoticeControllerTests::widget_isFramelessOnTopAndDoesNotActivate()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);
  feedNotice(client, QStringLiteral("laptop"));

  const auto flags = controller.noticeWidget()->windowFlags();
  QVERIFY(bool(flags & Qt::FramelessWindowHint));
  QVERIFY(bool(flags & Qt::WindowStaysOnTopHint));
  QVERIFY(bool(flags & Qt::Tool));
  QVERIFY(controller.noticeWidget()->testAttribute(Qt::WA_ShowWithoutActivating));
  QVERIFY(controller.noticeWidget()->testAttribute(Qt::WA_TransparentForMouseEvents));
  QCOMPARE(controller.noticeWidget()->focusPolicy(), Qt::NoFocus);
}

void SwitchNoticeControllerTests::holdTime_comesFromTheSettingAndIsBounded()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);
  feedNotice(client, QStringLiteral("laptop"));
  QCOMPARE(controller.noticeWidget()->holdMs(), 10000);

  // a hand-edited settings file cannot stretch the notice beyond the dialog's range
  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 99);
  feedNotice(client, QStringLiteral("laptop"));
  QCOMPARE(controller.noticeWidget()->holdMs(), 10000);

  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 0);
  feedNotice(client, QStringLiteral("laptop"));
  QCOMPARE(controller.noticeWidget()->holdMs(), 1000);

  Settings::setValue(Settings::Gui::SwitchNoticeDurationSeconds, 3);
  feedNotice(client, QStringLiteral("laptop"));
  QCOMPARE(controller.noticeWidget()->holdMs(), 3000);
}

void SwitchNoticeControllerTests::secondNotice_replacesTheOneShown()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);

  feedNotice(client, QStringLiteral("laptop"));
  const auto first = controller.noticeWidget();
  feedNotice(client, QStringLiteral("desk"));

  // one window, and it shows the last notice
  QCOMPARE(controller.noticeWidget(), first);
  QVERIFY(first->isNoticeVisible());
  QCOMPARE(first->text(), QStringLiteral("Switched to desk"));
}

void SwitchNoticeControllerTests::noticeWhileFading_isShownFullyAgain()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);
  feedNotice(client, QStringLiteral("laptop"));
  fireHoldTimer(*controller.noticeWidget());
  QVERIFY(controller.noticeWidget()->isFading());

  feedNotice(client, QStringLiteral("desk"));

  QVERIFY(!controller.noticeWidget()->isFading());
  QCOMPARE(controller.noticeWidget()->windowOpacity(), 1.0);
  QCOMPARE(controller.noticeWidget()->text(), QStringLiteral("Switched to desk"));
}

void SwitchNoticeControllerTests::holdTimeOver_fadesAndThenHides()
{
  RecordingClient client;
  SwitchNoticeController controller(&client);
  feedNotice(client, QStringLiteral("laptop"));
  auto &widget = *controller.noticeWidget();

  // the hold time ends without waiting for the real timer
  fireHoldTimer(widget);
  QVERIFY(widget.isNoticeVisible());
  QVERIFY(widget.isFading());

  endFade(widget);
  QVERIFY(!widget.isNoticeVisible());
  QVERIFY(!widget.isFading());
}

void SwitchNoticeControllerTests::soundOff_playsNothing()
{
  Settings::setValue(Settings::Gui::SwitchNoticeSound, false);
  RecordingClient client;
  SwitchNoticeController controller(&client);
  SoundSink sink;
  controller.setSoundAction(sink.action());

  feedNotice(client, QStringLiteral("laptop"));

  QCOMPARE(sink.count, 0);
}

void SwitchNoticeControllerTests::soundOn_playsPerNotice()
{
  Settings::setValue(Settings::Gui::SwitchNoticeSound, true);
  RecordingClient client;
  SwitchNoticeController controller(&client);
  SoundSink sink;
  controller.setSoundAction(sink.action());

  feedNotice(client, QStringLiteral("laptop"));
  feedNotice(client, QStringLiteral("desk"));
  QCOMPARE(sink.count, 2);

  // no notice, no sound
  setNoticeEnabled(false);
  feedNotice(client, QStringLiteral("laptop"));
  QCOMPARE(sink.count, 2);
}

void SwitchNoticeControllerTests::attach_keepsOneControllerForTheLastClient()
{
  QObject owner;
  RecordingClient first;
  RecordingClient second;
  SwitchNoticeController::attach(&first, &owner);
  SwitchNoticeController::attach(&second, &owner);

  QCOMPARE(owner.findChildren<SwitchNoticeController *>().size(), 1);
  const auto *controller = owner.findChildren<SwitchNoticeController *>().constFirst();
  QVERIFY(controller);

  // only the client of the last session is listened to
  feedNotice(first, QStringLiteral("laptop"));
  QVERIFY(!controller->noticeWidget());
  feedNotice(second, QStringLiteral("desk"));
  QVERIFY(controller->noticeWidget());
  QCOMPARE(controller->noticeWidget()->text(), QStringLiteral("Switched to desk"));
}

void SwitchNoticeControllerTests::attach_endsTheNoticeOfTheLastClient()
{
  QObject owner;
  RecordingClient first;
  RecordingClient second;

  SwitchNoticeController::attach(&first, &owner);
  const auto *old = owner.findChildren<SwitchNoticeController *>().constFirst();
  feedNotice(first, QStringLiteral("laptop"));
  QPointer<SwitchNoticeWidget> oldWidget(old->noticeWidget());
  QVERIFY(oldWidget);
  QVERIFY(oldWidget->isNoticeVisible());

  SwitchNoticeController::attach(&second, &owner);

  // the notice of the ended session is gone with its window
  QVERIFY(oldWidget.isNull());
}

QTEST_MAIN(SwitchNoticeControllerTests)

#include "SwitchNoticeControllerTests.moc"
