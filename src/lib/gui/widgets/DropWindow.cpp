/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindow.h"

#include "ComputerSetupModel.h"
#include "common/Settings.h"
#include "gui/core/FileTransferNotifier.h"
#include "widgets/DropTargetArea.h"
#include "widgets/DropWindowPlacement.h"

#include <QCursor>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace deskflow::gui {

DropWindow::~DropWindow()
{
  // the renew timer is a child and dies here; release any pause it was renewing
  releaseSwitchPause();
}

DropWindow::DropWindow(FileTransferController *controller, int renewalMs, QWidget *parent)
    : QWidget(parent),
      m_controller{controller}
{
  setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
  setAcceptDrops(true);

  m_autoHideTimer = new QTimer(this);
  m_autoHideTimer->setSingleShot(true);
  connect(m_autoHideTimer, &QTimer::timeout, this, &DropWindow::hide);

  m_renewTimer = new QTimer(this);
  m_renewTimer->setInterval(renewalMs);
  connect(m_renewTimer, &QTimer::timeout, this, &DropWindow::renewSwitchPause);

  buildUi();

  if (m_controller) {
    // the controller holds the places of the list before it tells the list
    connect(m_controller, &FileTransferController::fileTargetsReceived, this, [this](const QStringList &targets, int) {
      m_targetArea->setTargets(targets, m_controller->fileTargetPlaces());
    });
    connect(m_controller, &FileTransferController::transferStatusUpdated, this, &DropWindow::onTransferStatusUpdated);

    m_targetArea->setTargets(m_controller->fileTargets(), m_controller->fileTargetPlaces());
  }
}

void DropWindow::buildUi()
{
  m_fileLabel = new QLabel(this);
  m_fileLabel->setWordWrap(true);
  m_fileLabel->hide();

  m_stateLabel = new QLabel(this);
  m_stateLabel->hide();

  m_progress = new QProgressBar(this);
  m_progress->hide();

  m_cancelButton = new QPushButton(this);
  m_cancelButton->hide();
  connect(m_cancelButton, &QPushButton::clicked, this, &DropWindow::cancelTransfer);

  m_targetArea = new DropTargetArea(this);
  connect(m_targetArea, &DropTargetArea::sendRequested, this, &DropWindow::sendTo);

  auto *layout = new QVBoxLayout(this);
  layout->addWidget(m_fileLabel);
  layout->addWidget(m_targetArea);
  layout->addWidget(m_stateLabel);
  layout->addWidget(m_progress);
  layout->addWidget(m_cancelButton);
}

void DropWindow::showAtCursor()
{
  if (!m_controller) {
    qWarning("not showing drop window, no file transfer controller");
    return;
  }

  auto *screen = QGuiApplication::screenAt(QCursor::pos());
  if (!screen) {
    screen = QGuiApplication::primaryScreen();
  }

  const auto geometry =
      dropWindowGeometry(screen->availableGeometry(), QCursor::pos(), sizeHint(), m_controller->targetEdges());
  setGeometry(geometry);

  QWidget::show();
  raise();
  activateWindow();
  m_targetArea->takeFocus();

  Q_EMIT windowShown();
  startAutoHideTimer();
}

void DropWindow::dragEnterEvent(QDragEnterEvent *event)
{
  // the layout grid's internal drag never carries a file
  if (event->mimeData()->hasFormat(ComputerSetupModel::mimeType())) {
    event->ignore();
    return;
  }

  if (!singleLocalFile(*event->mimeData()).isEmpty()) {
    event->acceptProposedAction();
    return;
  }

  event->ignore();
}

void DropWindow::dragMoveEvent(QDragMoveEvent *event)
{
  // the tile under the pointer is highlighted; a drop is taken anywhere on the window
  m_targetArea->setHover(m_targetArea->targetUnder(mapToGlobal(event->position().toPoint())));
  event->acceptProposedAction();
}

void DropWindow::dragLeaveEvent(QDragLeaveEvent *event)
{
  QWidget::dragLeaveEvent(event);
  m_targetArea->setHover(QString());
}

void DropWindow::dropEvent(QDropEvent *event)
{
  const auto path = singleLocalFile(*event->mimeData());
  if (path.isEmpty()) {
    event->ignore();
    return;
  }

  // on a tile the file goes to that computer at once; elsewhere it is taken
  // first and the user picks the target
  // the tile is found before the file label widens the layout above the map
  const auto target = m_targetArea->targetUnder(mapToGlobal(event->position().toPoint()));
  acceptFile(path);
  if (!target.isEmpty()) {
    sendTo(target);
  }
  event->acceptProposedAction();
}

void DropWindow::showEvent(QShowEvent *event)
{
  QWidget::showEvent(event);
  pauseSwitch();
  m_renewTimer->start();

  // a computer that joined since the last list is shown without a reconnect
  if (m_controller) {
    m_controller->requestFileTargets();
  }
}

void DropWindow::hideEvent(QHideEvent *event)
{
  QWidget::hideEvent(event);
  m_autoHideTimer->stop();
  m_renewTimer->stop();
  releaseSwitchPause();
  Q_EMIT windowHidden();
}

void DropWindow::renewSwitchPause()
{
  // a hide that the timer missed releases through hideEvent; this is a belt and braces check
  if (!isVisible()) {
    m_renewTimer->stop();
    return;
  }

  pauseSwitch();
}

void DropWindow::pauseSwitch()
{
  if (!m_controller) {
    return;
  }

  m_controller->pauseSwitch();
  m_pauseActive = true;
}

void DropWindow::releaseSwitchPause()
{
  if (!m_pauseActive) {
    return;
  }

  if (m_controller) {
    m_controller->releaseSwitchPause();
  }
  m_pauseActive = false;
}

void DropWindow::keyPressEvent(QKeyEvent *event)
{
  if (event->key() == Qt::Key_Escape) {
    hide();
    return;
  }

  if (m_targetArea->handleKey(event)) {
    return;
  }

  QWidget::keyPressEvent(event);
}

void DropWindow::acceptFile(const QString &path)
{
  m_filePath = path;
  m_target.clear();
  m_transferId = 0;
  m_awaitingTransferId = false;

  m_fileLabel->setText(QFileInfo(path).fileName());
  m_fileLabel->show();
  m_stateLabel->hide();
  m_progress->hide();
  m_cancelButton->hide();

  qDebug("drop window accepted file: %s", qPrintable(path));
  startAutoHideTimer();
}

void DropWindow::sendTo(const QString &target)
{
  if (!m_controller) {
    qWarning("not sending file, no file transfer controller");
    return;
  }

  if (m_filePath.isEmpty()) {
    qWarning("not sending file, drop window has no file");
    return;
  }

  // the pause is released before the send so the cursor is free at once
  releaseSwitchPause();

  m_target = target;
  m_controller->sendFile(target, m_filePath);
  m_awaitingTransferId = true;

  m_stateLabel->show();
  m_progress->show();
  m_cancelButton->show();
  m_progress->setRange(0, 0); // busy until the first progress report arrives
  m_cancelButton->setEnabled(true);

  Q_EMIT sendStarted();
  hide();
}

void DropWindow::cancelTransfer()
{
  if (!m_controller) {
    qWarning("not cancelling transfer, no file transfer controller");
    return;
  }

  if (m_transferId == 0) {
    qDebug("not cancelling transfer, no transfer id known");
    return;
  }

  m_controller->cancelFile(m_transferId);
  m_cancelButton->setEnabled(false);
}

void DropWindow::onTransferStatusUpdated(
    quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name,
    const QString &peer, const QString &path, const QString &role
)
{
  // A report that says the computer, the file and the direction identifies its
  // transfer: this window claims only a sending of its own file to its own
  // target, not a file arriving at the same time. A report without the three
  // is of a core before them, and the first one after a send is taken, as
  // it always was.
  if (m_awaitingTransferId) {
    const bool identified = !peer.isEmpty() && !path.isEmpty() && !role.isEmpty();
    const bool own = identified && role == deskflow::ipc::TransferStates::Sending && path == m_filePath &&
                     peer.compare(m_target, Qt::CaseInsensitive) == 0;
    if (own || !identified) {
      m_transferId = id;
      m_awaitingTransferId = false;
    }
  }

  if (id != m_transferId) {
    return;
  }

  // a send that waits for the other computer to confirm is on its way, not a failure
  if (state == deskflow::ipc::TransferStates::Sending && error == deskflow::ipc::TransferReasons::Asked) {
    updateProgress(tr("Waiting for the other computer…"), transferred, size);
    return;
  }

  auto text = state;
  if (!error.isEmpty()) {
    text = QStringLiteral("%1: %2").arg(state, FileTransferNotifier::failureText(error));
  }
  updateProgress(text, transferred, size);
}

void DropWindow::updateProgress(const QString &text, qint64 transferred, qint64 size)
{
  m_stateLabel->setText(text);
  m_stateLabel->show();
  m_progress->show();
  m_cancelButton->show();

  if (size > 0) {
    m_progress->setRange(0, 100);
    m_progress->setValue(static_cast<int>(std::clamp<qint64>(transferred * 100 / size, qint64(0), qint64(100))));
  } else {
    m_progress->setRange(0, 0);
  }
}

void DropWindow::startAutoHideTimer()
{
  const int seconds = Settings::value(Settings::FileTransfer::WindowAutoHideSeconds).toInt();
  m_autoHideTimer->start(seconds * 1000);
}

} // namespace deskflow::gui
