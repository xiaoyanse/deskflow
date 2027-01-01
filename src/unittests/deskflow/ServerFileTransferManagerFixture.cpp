/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ServerFileTransferManagerFixture.h"

#include <QString>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace deskflow::test {

ManagerWorld::ManagerWorld()
{
  manager = std::make_unique<server::ServerFileTransferManager>(QString("s"), environment());
}

server::ServerFileEnvironment ManagerWorld::environment()
{
  server::ServerFileEnvironment env;
  env.clock = [this] { return now; };
  env.sinkFactory = [this](const QString &) -> filetransfer::SinkFactory { return [this] { return sink(); }; };
  env.engineFactory = fakeEngineFactory([this] { return now; }, &engines);
  env.openSource = [this](const QString &path) { return open(path); };
  env.neighbourSides = [this] { return sides; };
  env.setSwitchPaused = [this](double seconds) { pauses.push_back(seconds); };
  env.placesOf = [this](const QStringList &names) {
    QList<payload::FileTargetPlace> places;
    for (const auto &place : layout) {
      if (names.contains(place.name)) {
        places.append(place);
      }
    }
    return places;
  };
  env.gui.transfer = [this](const payload::FileTransferState &state) {
    guiStates.push_back(state);
    // "id state transferred size error name", without the parts that are empty
    const std::vector<std::string> parts{std::to_string(state.id),          state.state.toStdString(),
                                         std::to_string(state.transferred), std::to_string(state.size),
                                         state.error.toStdString(),         state.name.toStdString()};
    std::string line;
    for (const auto &part : parts) {
      if (!part.empty()) {
        line += line.empty() ? "" : " ";
        line += part;
      }
    }
    gui.push_back(line);
  };
  env.gui.targets = [this](const payload::FileTargets &targets) {
    std::string line = "targets";
    for (const auto &target : targets.targets) {
      line += " " + target.toStdString();
    }
    gui.push_back(text(line, targets.edges));
    guiPlaces.push_back(targets.places);
  };
  env.gui.pause = [this](const payload::SwitchPauseState &state) {
    gui.push_back(text("pause", state.paused ? 1 : 0, state.secondsLeft));
  };
  env.gui.receiveRequest = [this](const payload::FileReceiveRequest &request) {
    // the source is left out when empty, as the payload does
    QString line = QStringLiteral("ask %1 %2 %3").arg(request.id).arg(request.name).arg(request.size);
    if (!request.source.isEmpty()) {
      line += QLatin1Char(' ') + request.source;
    }
    gui.push_back(line.toStdString());
  };
  env.gui.receiveResolved = [this](const payload::FileReceiveResolved &resolved) {
    gui.push_back(QStringLiteral("resolved %1 %2").arg(resolved.id).arg(resolved.reason).toStdString());
  };
  return env;
}

ReceiverSink ManagerWorld::sink()
{
  ++factories;
  // the temp file lives as long as the last copy of the sink, as on disk
  auto temp = std::make_shared<std::string>();
  ReceiverSink result;
  result.openTemp = [] { return true; };
  result.write = [temp](const char *data, uint32_t size) {
    temp->append(data, size);
    return true;
  };
  result.nameExists = [this](const QString &name) { return landed.count(name.toStdString()) != 0; };
  result.renameTemp = [this, temp](const QString &name) {
    landed.insert(name.toStdString());
    contents[name.toStdString()] = *temp;
    return true;
  };
  result.discardTemp = [this, temp] {
    ++discards;
    temp->clear();
  };
  return result;
}

std::optional<server::OpenedFile> ManagerWorld::open(const QString &path)
{
  const auto it = files.find(path);
  if (it == files.end()) {
    return std::nullopt;
  }
  return server::OpenedFile{it->second.size(), sourceOf(it->second)};
}

TestFilePeerPort *ManagerWorld::connect(const void *key, const QString &name, int minor)
{
  auto kept = std::make_shared<TestFilePeerPort>();
  ports.push_back(kept);
  manager->addPeer(key, name, minor, std::make_unique<KeptPort>(kept));
  return kept.get();
}

size_t ManagerWorld::asks() const
{
  return static_cast<size_t>(std::count_if(gui.begin(), gui.end(), [](const std::string &line) {
    return line.rfind("ask ", 0) == 0;
  }));
}

void ManagerWorld::enable(int maxSizeMb, bool ask)
{
  filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = QString("receive");
  settings.askBeforeReceive = ask;
  settings.maxSizeMb = maxSizeMb;
  manager->applySettings(settings);
}

} // namespace deskflow::test
