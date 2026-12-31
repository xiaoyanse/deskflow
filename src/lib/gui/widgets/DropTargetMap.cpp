/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropTargetMap.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>

#include <algorithm>

namespace deskflow::gui {

namespace {

constexpr qreal kBodyHeightRatio = 0.78;
constexpr qreal kNeckHeightRatio = 0.10;
constexpr qreal kNeckWidthRatio = 0.20;
constexpr qreal kBaseHeightRatio = 0.06;
constexpr qreal kBaseWidthRatio = 0.36;
constexpr qreal kCornerRadius = 4.0;
constexpr qreal kTextPadding = 6.0;
constexpr qreal kMinNamePointSize = 8.0;
constexpr qreal kNormalPenWidth = 1.0;
constexpr qreal kFocusPenWidth = 2.0;

/**
 * @brief draws one monitor-shaped tile: rounded body, stand, base and the
 *        machine name, with the outline and fill taken from the palette.
 */
void paintTile(
    QPainter &painter, const DropTargetTile &tile, const QPalette &palette, bool isSelf, bool unreachable, bool hovered,
    bool selected, const QString &role
)
{
  const auto group = unreachable ? QPalette::Disabled : QPalette::Active;
  const auto &rect = tile.rect;

  const qreal bodyHeight = rect.height() * kBodyHeightRatio;
  const QRectF body(rect.left(), rect.top(), rect.width(), bodyHeight);

  QPen pen;
  QBrush brush;
  if (hovered || selected) {
    pen = {palette.color(group, QPalette::Highlight), kFocusPenWidth};
    brush = hovered ? QBrush(palette.color(group, QPalette::Highlight)) : palette.brush(group, QPalette::Base);
  } else if (isSelf) {
    pen = {palette.color(group, QPalette::WindowText), kFocusPenWidth};
    brush = palette.brush(group, QPalette::Window);
  } else {
    pen = {palette.color(group, QPalette::Mid), kNormalPenWidth};
    brush = palette.brush(group, QPalette::Base);
  }

  painter.setPen(pen);
  painter.setBrush(brush);
  painter.drawRoundedRect(body, kCornerRadius, kCornerRadius);

  // stand and base stay in the non-highlight color so the body carries the state
  painter.setPen({palette.color(group, QPalette::Mid), kNormalPenWidth});
  painter.setBrush(palette.brush(group, QPalette::Mid));
  const qreal centreX = rect.center().x();
  painter.drawRect(
      QRectF{
          centreX - rect.width() * kNeckWidthRatio / 2, body.bottom(), rect.width() * kNeckWidthRatio,
          rect.height() * kNeckHeightRatio
      }
  );
  painter.drawRect(
      QRectF{
          centreX - rect.width() * kBaseWidthRatio / 2, body.bottom() + rect.height() * kNeckHeightRatio,
          rect.width() * kBaseWidthRatio, rect.height() * kBaseHeightRatio
      }
  );

  // shrink the name down to the minimum point size before eliding it
  auto font = painter.font();
  font.setBold(isSelf);
  auto metrics = QFontMetrics{font};
  const qreal maxWidth = body.width() - 2 * kTextPadding;
  while (font.pointSizeF() > kMinNamePointSize && metrics.horizontalAdvance(tile.name) > maxWidth) {
    font.setPointSizeF((std::max)(kMinNamePointSize, font.pointSizeF() - 1.0));
    metrics = QFontMetrics{font};
  }
  painter.setFont(font);
  painter.setPen(
      hovered ? palette.color(group, QPalette::HighlightedText) : palette.color(group, QPalette::WindowText)
  );
  const bool hasRole = !role.isEmpty() && body.height() >= 2 * metrics.height();
  auto nameRect = body;
  if (hasRole) {
    nameRect.setBottom(body.center().y());
  }
  painter.drawText(nameRect, Qt::AlignCenter, metrics.elidedText(tile.name, Qt::ElideRight, int(maxWidth)));
  if (hasRole) {
    auto roleRect = body;
    roleRect.setTop(body.center().y());
    painter.drawText(roleRect, Qt::AlignCenter, metrics.elidedText(role, Qt::ElideRight, int(maxWidth)));
  }
}

} // namespace

DropTargetMap::DropTargetMap(QWidget *parent) : QWidget(parent)
{
  setMouseTracking(true);
  setFocusPolicy(Qt::StrongFocus);
}

void DropTargetMap::setPlaces(const QList<DropTargetItem> &places, const QString &selfLabel)
{
  m_places = places;
  m_selfLabel = selfLabel;
  m_remoteHost.clear();
  // Places are relative to the host; a non-self origin identifies the remote host.
  for (const auto &place : m_places) {
    if (place.col == 0 && place.row == 0 && !place.isSelf) {
      m_remoteHost = place.name;
      break;
    }
  }
  m_hovered.clear();
  m_selected.clear();
  relayout();
  updateGeometry();
  update();
}

QList<DropTargetItem> DropTargetMap::places() const
{
  return m_places;
}

QString DropTargetMap::selfLabel() const
{
  return m_selfLabel;
}

QString DropTargetMap::roleLabel(const QString &name) const
{
  if (m_remoteHost.isEmpty() || !isReachable(name)) {
    return {};
  }
  return name == m_remoteHost ? tr("Host") : tr("Via host");
}

QList<QString> DropTargetMap::reachableTargets() const
{
  return keyboardGeometry().selectableNames();
}

DropTargetGeometry DropTargetMap::keyboardGeometry() const
{
  auto geometry = m_geometry;
  for (auto &tile : geometry.tiles) {
    tile.selectable = tile.selectable && isReachable(tile.name);
  }
  return geometry;
}

void DropTargetMap::setUnreachable(const QStringList &names)
{
  m_unreachable = QSet<QString>(names.cbegin(), names.cend());
  relayout();
  update();
}

bool DropTargetMap::isReachable(const QString &name) const
{
  for (const auto &item : m_places) {
    if (item.name == name) {
      return !item.isSelf && !m_unreachable.contains(name);
    }
  }
  return false;
}

QString DropTargetMap::hoveredTarget() const
{
  return m_hovered;
}

QString DropTargetMap::selectedTarget() const
{
  return m_selected;
}

void DropTargetMap::setSelectedTarget(const QString &name)
{
  // unknown names, the self tile and unreachable tiles are never selected
  if (name == m_selected || !m_geometry.selectableNames().contains(name) || !isReachable(name)) {
    return;
  }
  m_selected = name;
  update();
}

QSize DropTargetMap::sizeHint() const
{
  if (m_places.isEmpty()) {
    return {0, 0};
  }
  return layoutTargets(m_places, kMaxViewportSize).bounds.toAlignedRect().size();
}

QString DropTargetMap::effectiveTargetAt(const QPointF &position) const
{
  const auto name = targetAt(m_geometry, position);
  return !name.isEmpty() && isReachable(name) ? name : QString();
}

QString DropTargetMap::reachableTargetAt(const QPointF &position) const
{
  return effectiveTargetAt(position);
}

void DropTargetMap::relayout()
{
  m_geometry = layoutTargets(m_places, QSizeF(size()));
  m_hovered.clear();

  // keep the selection when it stays valid, otherwise fall back to the first tile
  const auto selectable = m_geometry.selectableNames();
  if (selectable.contains(m_selected) && isReachable(m_selected)) {
    return;
  }
  m_selected.clear();
  for (const auto &name : selectable) {
    if (isReachable(name)) {
      m_selected = name;
      break;
    }
  }
}

void DropTargetMap::setHovered(const QString &name)
{
  if (name == m_hovered) {
    return;
  }
  m_hovered = name;
  update();
  Q_EMIT targetHovered(m_hovered);
}

bool DropTargetMap::event(QEvent *event)
{
  // QWidget would move the keyboard focus on tab before keyPressEvent saw it
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Tab) {
    keyPressEvent(static_cast<QKeyEvent *>(event));
    return true;
  }
  return QWidget::event(event);
}

void DropTargetMap::paintEvent(QPaintEvent *event)
{
  QWidget::paintEvent(event);
  if (m_geometry.tiles.isEmpty()) {
    return;
  }

  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  for (const auto &tile : m_geometry.tiles) {
    auto display = tile;
    if (!tile.selectable && !m_selfLabel.isEmpty()) {
      display.name = m_selfLabel;
    }
    paintTile(
        painter, display, palette(), !tile.selectable, !isReachable(tile.name), tile.name == m_hovered,
        tile.name == m_selected, roleLabel(tile.name)
    );
  }
}

void DropTargetMap::resizeEvent(QResizeEvent *event)
{
  QWidget::resizeEvent(event);
  relayout();
  update();
}

void DropTargetMap::mouseMoveEvent(QMouseEvent *event)
{
  setHovered(effectiveTargetAt(event->position()));
}

void DropTargetMap::mousePressEvent(QMouseEvent *event)
{
  m_pressed = effectiveTargetAt(event->position());
}

void DropTargetMap::mouseReleaseEvent(QMouseEvent *event)
{
  const auto name = effectiveTargetAt(event->position());
  const auto pressed = m_pressed;
  m_pressed.clear();
  if (!name.isEmpty() && name == pressed) {
    setSelectedTarget(name);
    Q_EMIT targetActivated(name);
  }
}

void DropTargetMap::leaveEvent(QEvent *event)
{
  QWidget::leaveEvent(event);
  setHovered(QString());
}

void DropTargetMap::keyPressEvent(QKeyEvent *event)
{
  switch (event->key()) {
  case Qt::Key_Left:
  case Qt::Key_Right:
  case Qt::Key_Up:
  case Qt::Key_Down:
    setSelectedTarget(nextTarget(keyboardGeometry(), m_selected, Qt::Key(event->key())));
    event->accept();
    return;
  case Qt::Key_Tab:
    setSelectedTarget(nextInTabOrder(keyboardGeometry(), m_selected));
    event->accept();
    return;
  case Qt::Key_Return:
  case Qt::Key_Enter:
    if (!m_selected.isEmpty() && isReachable(m_selected)) {
      Q_EMIT targetActivated(m_selected);
    }
    event->accept();
    return;
  default:
    QWidget::keyPressEvent(event);
  }
}

} // namespace deskflow::gui
