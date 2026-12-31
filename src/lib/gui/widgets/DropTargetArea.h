/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QList>
#include <QStringList>
#include <QWidget>

class QKeyEvent;
class QMimeData;
class QLabel;
class QScrollArea;
class QVBoxLayout;

namespace deskflow::gui {

class DropTargetMap;

/**
 * @brief singleLocalFile gives the local file of a drop that carries exactly
 *        one; empty for any other drop.
 */
QString singleLocalFile(const QMimeData &mimeData);

/**
 * @brief DropTargetArea is the content area of the drop window: the miniature
 *        of the layout while the core told where the computers are, and one
 *        button per target that has no place in it. Without any place it is
 *        the button list alone.
 *
 * A tile or a button of a target asks the window to send to it. Tiles of
 * computers that are no target are greyed out and do not react.
 */
class DropTargetArea : public QWidget
{
  Q_OBJECT

public:
  explicit DropTargetArea(QWidget *parent = nullptr);

  /**
   * @brief setTargets shows the targets at their places; the self computer is
   *        drawn but never selectable. A target without a place, and every
   *        target while there is no place at all, gets a button.
   */
  void setTargets(const QStringList &targets, const QList<deskflow::ipc::FileTargetPlace> &places);

  /**
   * @brief targetUnder tells the target tile under a global position; empty
   *        over a gap, the self tile, a greyed tile or while the map is hidden.
   */
  QString targetUnder(const QPoint &globalPos) const;

  /**
   * @brief setHover highlights the target tile under a dragging pointer; an
   *        empty name clears the highlight.
   */
  void setHover(const QString &name);

  /**
   * @brief takeFocus focuses the map or the first available button.
   */
  void takeFocus();

  /**
   * @brief handleKey lets the map walk its tiles on the arrow, return and tab
   *        keys while the window itself holds the focus; tells whether the key
   *        was taken. With a button focused the key stays with the button.
   */
  bool handleKey(QKeyEvent *event);

Q_SIGNALS:
  /**
   * @brief sendRequested tells that the user dropped on, clicked or pressed
   *        return on the target.
   */
  void sendRequested(const QString &target);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  DropTargetMap *m_map = nullptr;
  QWidget *m_mapSpacer = nullptr;
  QScrollArea *m_list = nullptr;
  QVBoxLayout *m_listLayout = nullptr;
  QLabel *m_noLayoutLabel = nullptr;
  QLabel *m_emptyLabel = nullptr;
  int m_buttonCount = 0;
};

} // namespace deskflow::gui
