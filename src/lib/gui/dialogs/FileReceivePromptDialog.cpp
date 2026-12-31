/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FileReceivePromptDialog.h"

#include "common/IpcPayload.h"

#include <QCloseEvent>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace deskflow::gui {

namespace {

constexpr int kMaxNameChars = 200;
constexpr int kCountdownIntervalMs = 1000;

/**
 * @brief isUnsafeToRead tells whether a character can hide or rewrite what follows it.
 */
bool isUnsafeToRead(const QChar &character)
{
  const auto category = character.category();
  return category == QChar::Other_Control || category == QChar::Other_Format || category == QChar::Separator_Line ||
         category == QChar::Separator_Paragraph;
}

/**
 * @brief resolutionText is the sentence shown for the way the core ended the request.
 */
QString resolutionText(const QString &reason)
{
  using deskflow::ipc::ReceiveResolutionReasons;
  if (reason == ReceiveResolutionReasons::TimedOut) {
    return FileReceivePromptDialog::tr("No answer in time. Nothing was received.");
  }
  if (reason == ReceiveResolutionReasons::Cancelled) {
    return FileReceivePromptDialog::tr("The other computer withdrew the request. Nothing was received.");
  }
  return FileReceivePromptDialog::tr("The request is closed.");
}

} // namespace

FileReceivePromptDialog::FileReceivePromptDialog(
    quint32 id, const QString &source, const QString &name, qint64 size, QWidget *parent
)
    : QDialog(parent),
      m_id{id}
{
  setObjectName(QStringLiteral("fileReceivePromptDialog"));
  setWindowTitle(tr("Incoming file"));

  // Above everything, so it is seen while another computer has the keyboard and
  // mouse; not modal and shown without taking the focus, so it interrupts no
  // work in hand and nothing is typed into it by accident. The answer is a click.
  setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::WindowStaysOnTopHint);
  setAttribute(Qt::WA_ShowWithoutActivating);

  auto *header = new QLabel(tr("Another computer wants to send a file. Take it?"), this);
  header->setObjectName(QStringLiteral("headerLabel"));

  m_lblSource = new QLabel(this);
  m_lblSource->setObjectName(QStringLiteral("sourceLabel"));
  m_lblSource->setTextFormat(Qt::PlainText);
  m_lblSource->setText(tr("From: %1").arg(displayName(source)));
  m_lblSource->setVisible(!source.isEmpty());

  auto *file = new QLabel(displayName(name), this);
  file->setObjectName(QStringLiteral("fileLabel"));
  file->setTextFormat(Qt::PlainText);
  file->setWordWrap(true);

  auto *sizeLabel = new QLabel(QLocale::system().formattedDataSize(static_cast<qreal>(size)), this);
  sizeLabel->setObjectName(QStringLiteral("sizeLabel"));

  m_lblCountdown = new QLabel(this);
  m_lblCountdown->setObjectName(QStringLiteral("countdownLabel"));

  m_btnAccept = new QPushButton(tr("Receive"), this);
  m_btnAccept->setObjectName(QStringLiteral("acceptButton"));
  m_btnDecline = new QPushButton(tr("Decline"), this);
  m_btnDecline->setObjectName(QStringLiteral("declineButton"));

  auto *buttons = new QDialogButtonBox(this);
  buttons->addButton(m_btnDecline, QDialogButtonBox::ActionRole);
  buttons->addButton(m_btnAccept, QDialogButtonBox::ActionRole);

  auto *layout = new QVBoxLayout(this);
  layout->addWidget(header);
  layout->addWidget(m_lblSource);
  layout->addWidget(file);
  layout->addWidget(sizeLabel);
  layout->addWidget(buttons);
  layout->addWidget(m_lblCountdown);

  // the label starts with the full time and counts down on every tick
  m_lblCountdown->setText(tr("%n second(s) left before the request is declined.", "", m_secondsLeft));
  m_timer = new QTimer(this);
  m_timer->setInterval(kCountdownIntervalMs);
  m_timer->setTimerType(Qt::VeryCoarseTimer);
  connect(m_timer, &QTimer::timeout, this, &FileReceivePromptDialog::tick);

  connect(m_btnAccept, &QPushButton::clicked, this, [this] {
    Q_EMIT answered(m_id, true);
    finish();
  });
  connect(m_btnDecline, &QPushButton::clicked, this, &FileReceivePromptDialog::decline);
}

void FileReceivePromptDialog::resolve(const QString &reason)
{
  if (m_ending) {
    return;
  }
  m_resolution = reason;
  m_ending = true;
  m_timer->stop();
  m_btnAccept->setEnabled(false);
  m_btnDecline->setEnabled(false);

  // an answer of the user needs no explanation; the other two do
  if (reason == deskflow::ipc::ReceiveResolutionReasons::Accepted ||
      reason == deskflow::ipc::ReceiveResolutionReasons::Declined) {
    finish();
    return;
  }
  showResolution(reason);
  QTimer::singleShot(m_closeDelayMs, this, &FileReceivePromptDialog::finish);
}

QString FileReceivePromptDialog::displayName(const QString &name)
{
  QString shown;
  shown.reserve(name.size());
  for (const QChar &character : name) {
    shown.append(isUnsafeToRead(character) ? QChar('_') : character);
  }
  if (shown.size() > kMaxNameChars) {
    shown = shown.left(kMaxNameChars - 1) + QChar(0x2026);
  }
  return shown;
}

void FileReceivePromptDialog::tick()
{
  if (m_ending) {
    return;
  }
  m_secondsLeft--;
  if (m_secondsLeft <= 0) {
    decline();
    return;
  }
  m_lblCountdown->setText(tr("%n second(s) left before the request is declined.", "", m_secondsLeft));
}

void FileReceivePromptDialog::showEvent(QShowEvent *event)
{
  QDialog::showEvent(event);
  if (!m_ending) {
    m_timer->start();
  }
}

void FileReceivePromptDialog::closeEvent(QCloseEvent *event)
{
  // the close button is a decline like any other way of dropping the request
  decline();
  event->accept();
}

void FileReceivePromptDialog::decline()
{
  if (m_ending) {
    return;
  }
  Q_EMIT answered(m_id, false);
  finish();
}

/**
 * @brief finish hides the dialog for good: no answer, no countdown and no resolution acts on it after this.
 */
void FileReceivePromptDialog::finish()
{
  m_ending = true;
  m_timer->stop();
  hide();
  Q_EMIT closed();
}

void FileReceivePromptDialog::showResolution(const QString &reason)
{
  m_lblCountdown->setText(resolutionText(reason));
}

void FileReceivePromptDialog::reject()
{
  // the escape key is a decline; a dialog that is already ending answers nothing again
  if (m_ending) {
    return;
  }
  decline();
}

} // namespace deskflow::gui
