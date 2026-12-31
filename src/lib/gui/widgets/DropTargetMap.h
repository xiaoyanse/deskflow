/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "DropTargetLayout.h"

#include <QSet>
#include <QWidget>

namespace deskflow::gui {

/**
 * @brief DropTargetMap is the self-painted miniature of the screen layout: one
 *        monitor-shaped tile per computer place, with the machine name, a
 *        highlighted non-selectable tile for the self computer, hover and
 *        keyboard states and a grey disabled state for unreachable targets.
 *
 * The widget is empty (it paints nothing and has a zero size hint) until
 * setPlaces gives it data; the caller falls back to the button list then.
 * Colors come from the palette, no stylesheet is involved.
 */
class DropTargetMap : public QWidget
{
  Q_OBJECT

public:
  explicit DropTargetMap(QWidget *parent = nullptr);

  /**
   * @brief setPlaces replaces the places and relays the tiles; hover and
   *        selection are reset, selection then starts on the first selectable
   *        tile. An empty list empties the widget.
   */
  void setPlaces(const QList<DropTargetItem> &places, const QString &selfLabel = {});
  QString selfLabel() const;
  QString roleLabel(const QString &name) const;
  QList<QString> reachableTargets() const;

  QList<DropTargetItem> places() const;

  /**
   * @brief setUnreachable names the targets that are greyed out and do not
   *        react; names not listed are reachable. The self tile is never
   *        reachable regardless of this list.
   */
  void setUnreachable(const QStringList &names);

  /**
   * @brief isReachable tells whether a target may receive drops; the self tile
   *        and the unreachable names are not reachable.
   */
  bool isReachable(const QString &name) const;

  QString hoveredTarget() const;
  QString selectedTarget() const;

  /**
   * @brief setSelectedTarget moves the keyboard selection to a selectable,
   *        reachable tile; unknown, self or unreachable names are ignored.
   */
  void setSelectedTarget(const QString &name);

  QSize sizeHint() const override;

  /**
   * @brief reachableTargetAt tells the target tile under a position of this
   *        widget if it may receive a drop; an empty name for the gaps, the
   *        self tile, the unreachable tiles and anything outside. A window
   *        that owns the drag events of its children uses it to hit-test.
   */
  QString reachableTargetAt(const QPointF &position) const;

  /**
   * @brief setHovered highlights the named reachable tile, as it looks while
   *        the pointer rests on it; an empty name clears the hover. A window
   *        that owns the drag events of its children uses it while a drag
   *        passes over the map.
   */
  void setHovered(const QString &name);

Q_SIGNALS:
  /**
   * @brief targetActivated tells that the user dropped on, clicked or pressed
   *        return on a reachable target tile.
   */
  void targetActivated(const QString &name);

  /**
   * @brief targetHovered tells that the pointer moved onto a reachable target
   *        tile; an empty name tells that it left the tiles.
   */
  void targetHovered(const QString &name);

protected:
  /**
   * @brief event hands the tab key to the tiles before the keyboard focus
   * moves on: tab walks the tiles, the focus stays on the map.
   */
  bool event(QEvent *event) override;
  void paintEvent(QPaintEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void leaveEvent(QEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;

private:
  void relayout();
  DropTargetGeometry keyboardGeometry() const;

  /**
   * @brief effectiveTargetAt tells the reachable target under the position;
   *        self tiles, unreachable tiles and the gaps give an empty string.
   */
  QString effectiveTargetAt(const QPointF &position) const;

  QList<DropTargetItem> m_places;
  QSet<QString> m_unreachable;
  DropTargetGeometry m_geometry;
  QString m_selfLabel;
  QString m_remoteHost;
  QString m_hovered;
  QString m_selected;
  QString m_pressed;
};

} // namespace deskflow::gui
