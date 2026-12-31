/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ServerFileLayout.h"

#include "server/Config.h"

#include <map>
#include <queue>
#include <set>
#include <string>
#include <utility>

namespace deskflow::server {

namespace {

//! A cell of the layout, in columns and rows from the primary.
struct Cell
{
  int col;
  int row;

  bool operator<(const Cell &other) const
  {
    return col != other.col ? col < other.col : row < other.row;
  }
};

//! How far a link on \p side moves from the computer it leaves.
Cell step(Direction side)
{
  switch (side) {
    using enum Direction;
  case Left:
    return {-1, 0};
  case Right:
    return {1, 0};
  case Top:
    return {0, -1};
  case Bottom:
    return {0, 1};
  }
  return {0, 0};
}

/**
 * @brief cellsOf walks the layout from the primary \p root and gives the cell
 * of every computer reached, by its canonical name.
 */
std::map<std::string, Cell> cellsOf(const Config &config, const std::string &root)
{
  std::map<std::string, Cell> cells{{root, {0, 0}}};
  std::set<Cell> taken{{0, 0}};
  std::queue<std::string> pending;
  pending.push(root);
  while (!pending.empty()) {
    const std::string current = pending.front();
    pending.pop();
    const Cell here = cells.at(current);
    for (auto link = config.beginNeighbor(current), end = config.endNeighbor(current); link != end; ++link) {
      const std::string other = config.getCanonicalName(link->second.getName());
      // a computer that was reached before keeps the place it was given first
      if (other.empty() || cells.count(other) != 0) {
        continue;
      }
      const Cell move = step(link->first.getSide());
      const Cell there{here.col + move.col, here.row + move.row};
      // the cell belongs to another computer: this one is not placed, and
      // neither is what is reached only through it
      if (!taken.insert(there).second) {
        continue;
      }
      cells.emplace(other, there);
      pending.push(other);
    }
  }
  return cells;
}

} // namespace

QList<ipc::FileTargetPlace> placesFrom(const Config &config, const QString &primary, const QStringList &names)
{
  const std::string root = config.getCanonicalName(primary.toStdString());
  if (root.empty()) {
    return {};
  }
  const auto cells = cellsOf(config, root);

  QList<ipc::FileTargetPlace> places;
  for (const auto &name : names) {
    const auto cell = cells.find(config.getCanonicalName(name.toStdString()));
    if (cell != cells.end()) {
      places.append({name, cell->second.col, cell->second.row, cell->first == root});
    }
  }
  return places;
}

} // namespace deskflow::server
