/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropTargetArea.h"

#include "widgets/DropTargetMap.h"

#include <QApplication>
#include <QEvent>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

namespace deskflow::gui {

namespace {

/**
 * @brief Upper bound of the button list below the map, so that many targets
 *        without a place scroll instead of growing the window.
 */
constexpr int kListMaxHeight = 120;

/**
 * @brief Height of the gap between the map and what follows it.
 */
constexpr int kMapGapHeight = 8;

QList<DropTargetItem> itemsOf(const QList<deskflow::ipc::FileTargetPlace> &places)
{
  QList<DropTargetItem> items;
  for (const auto &place : places) {
    items.append({place.name, place.col, place.row, place.isSelf});
  }
  return items;
}

} // namespace

QString singleLocalFile(const QMimeData &mimeData)
{
  const auto urls = mimeData.urls();
  if (urls.size() != 1 || !urls.constFirst().isLocalFile()) {
    return {};
  }
  const auto path = urls.constFirst().toLocalFile();
  return QFileInfo(path).isFile() ? path : QString();
}

DropTargetArea::DropTargetArea(QWidget *parent) : QWidget(parent)
{
  m_map = new DropTargetMap(this);
  m_map->hide();
  m_map->installEventFilter(this);

  m_mapSpacer = new QWidget(this);
  m_mapSpacer->setFixedHeight(kMapGapHeight);
  m_mapSpacer->hide();

  m_list = new QScrollArea(this);
  m_list->setFrameShape(QFrame::NoFrame);
  m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_list->setSizeAdjustPolicy(QScrollArea::AdjustToContents);
  m_list->setFocusPolicy(Qt::NoFocus);
  m_list->hide();

  auto *listHost = new QWidget(m_list);
  m_listLayout = new QVBoxLayout(listHost);
  m_listLayout->setContentsMargins(0, 0, 0, 0);
  m_list->setWidget(listHost);

  m_noLayoutLabel = new QLabel(tr("Layout unavailable"), this);
  m_noLayoutLabel->hide();

  m_emptyLabel = new QLabel(tr("No computer to send to"), this);
  m_emptyLabel->hide();

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(m_map);
  layout->addWidget(m_mapSpacer);
  layout->addWidget(m_noLayoutLabel);
  layout->addWidget(m_list);
  layout->addWidget(m_emptyLabel);

  QObject::connect(m_map, &DropTargetMap::targetActivated, this, &DropTargetArea::sendRequested);
}

void DropTargetArea::setTargets(const QStringList &targets, const QList<deskflow::ipc::FileTargetPlace> &places)
{
  const auto items = itemsOf(places);

  // the map shows what has a place; a target keeps a button where it has none
  const bool showMap = !items.isEmpty();
  const bool showFallback = !showMap && !targets.isEmpty();
  m_map->setVisible(showMap || showFallback);
  m_mapSpacer->setVisible(showMap || showFallback);
  m_noLayoutLabel->setVisible(showFallback);
  if (showMap) {
    m_map->setPlaces(items, tr("This computer"));
    QStringList unreachable;
    for (const auto &item : items) {
      if (!item.isSelf && !targets.contains(item.name)) {
        unreachable.append(item.name);
      }
    }
    m_map->setUnreachable(unreachable);
  } else {
    m_map->setPlaces({{deskflow::ipc::SelfPlaceName, 0, 0, true}}, tr("This computer"));
    m_map->setUnreachable({});
  }
  m_map->setFocusPolicy(m_map->reachableTargets().isEmpty() ? Qt::NoFocus : Qt::StrongFocus);

  while (auto *item = m_listLayout->takeAt(0)) {
    if (auto *widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
  m_buttonCount = 0;

  const auto selectable = layoutTargets(items, QSizeF{}).selectableNames();
  for (const auto &target : targets) {
    if (selectable.contains(target)) {
      continue;
    }
    auto *button = new QPushButton(target, m_list);
    button->installEventFilter(this);
    QObject::connect(button, &QPushButton::clicked, this, [this, target] { Q_EMIT sendRequested(target); });
    m_listLayout->addWidget(button);
    m_buttonCount++;
  }

  m_list->setVisible(m_buttonCount > 0);
  // without the map the list takes the height it needs, as the window did before
  m_list->setMaximumHeight(showMap ? kListMaxHeight : QWIDGETSIZE_MAX);
  m_emptyLabel->setVisible(targets.isEmpty());

  if (!showMap) {
    qDebug("no file transfer places, drop window shows the target buttons");
  }
}

QString DropTargetArea::targetUnder(const QPoint &globalPos) const
{
  if (!m_map->isVisible()) {
    return {};
  }
  return m_map->reachableTargetAt(QPointF(m_map->mapFromGlobal(globalPos)));
}

void DropTargetArea::setHover(const QString &name)
{
  m_map->setHovered(name);
}

void DropTargetArea::takeFocus()
{
  if (m_map->isVisible() && !m_map->reachableTargets().isEmpty()) {
    m_map->setFocus(Qt::OtherFocusReason);
  } else if (auto *first = m_listLayout->itemAt(0)) {
    first->widget()->setFocus(Qt::OtherFocusReason);
  }
}

bool DropTargetArea::handleKey(QKeyEvent *event)
{
  // with a button focused the key is the button's: return sends to its target
  auto *focused = QApplication::focusWidget();
  if (!m_map->isVisible() || (focused && focused != window() && focused != m_map)) {
    return false;
  }

  switch (event->key()) {
  case Qt::Key_Left:
  case Qt::Key_Right:
  case Qt::Key_Up:
  case Qt::Key_Down:
  case Qt::Key_Tab:
  case Qt::Key_Backtab:
  case Qt::Key_Return:
  case Qt::Key_Enter:
    QCoreApplication::sendEvent(m_map, event);
    return true;
  default:
    return false;
  }
}

bool DropTargetArea::eventFilter(QObject *watched, QEvent *event)
{
  if (event->type() != QEvent::KeyPress) {
    return QWidget::eventFilter(watched, event);
  }
  auto *key = static_cast<QKeyEvent *>(event);

  // a push button leaves return to its parent; it is a click on the button
  if (auto *button = dynamic_cast<QPushButton *>(watched)) {
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
      button->click();
      return true;
    }
  }
  if (watched != m_map && !dynamic_cast<QPushButton *>(watched)) {
    return QWidget::eventFilter(watched, event);
  }
  if (key->key() != Qt::Key_Tab && key->key() != Qt::Key_Backtab) {
    return false;
  }

  const auto tiles = m_map->isVisible() ? m_map->reachableTargets() : QList<QString>{};
  const auto count = tiles.size() + m_listLayout->count();
  if (count == 0) {
    return false;
  }
  const bool backwards = key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier);
  auto index = tiles.indexOf(m_map->selectedTarget());
  if (auto *button = dynamic_cast<QPushButton *>(watched)) {
    index = tiles.size() + m_listLayout->indexOf(button);
  }
  const auto next = index < 0 ? (backwards ? count - 1 : 0) : (index + count + (backwards ? -1 : 1)) % count;
  const auto reason = backwards ? Qt::BacktabFocusReason : Qt::TabFocusReason;
  if (next < tiles.size()) {
    m_map->setSelectedTarget(tiles.at(next));
    m_map->setFocus(reason);
  } else {
    auto *button = m_listLayout->itemAt(static_cast<int>(next - tiles.size()))->widget();
    button->setFocus(reason);
    m_list->ensureWidgetVisible(button);
  }
  return true;
}

} // namespace deskflow::gui
