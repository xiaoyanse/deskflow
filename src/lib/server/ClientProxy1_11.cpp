/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ClientProxy1_11.h"

#include "base/Log.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "server/Server.h"

#include <algorithm>
#include <cstring>

namespace {

using deskflow::filetransfer::FileCell;
using deskflow::filetransfer::FileListMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileTargetedOfferMsg;
using deskflow::filetransfer::kMsgFFileListCells;

} // namespace

ClientProxy1_11::ClientProxy1_11(
    const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events
)
    : ClientProxy1_10(name, adoptedStream, server, events)
{
  // do nothing
}

void ClientProxy1_11::sendReleaseInput(uint16_t buttonMask)
{
  LOG_DEBUG("release input on \"%s\" with button mask 0x%04x", getName().c_str(), buttonMask);
  ProtocolUtil::writef(getStream(), kMsgCReleaseInput, buttonMask);
}

void ClientProxy1_11::sendFileOffer(const FileOfferMsg &msg)
{
  FileTargetedOfferMsg targeted;
  targeted.transferId = msg.transferId;
  targeted.sizeHigh = msg.sizeHigh;
  targeted.sizeLow = msg.sizeLow;
  targeted.fileName = msg.fileName;
  targeted.targetName = msg.targetName;
  deskflow::filetransfer::encode(*getStream(), targeted);
}

void ClientProxy1_11::readOffer(FileOfferMsg &msg)
{
  FileTargetedOfferMsg targeted;
  deskflow::filetransfer::decode(*getStream(), targeted);
  msg.transferId = targeted.transferId;
  msg.sizeHigh = targeted.sizeHigh;
  msg.sizeLow = targeted.sizeLow;
  msg.fileName = targeted.fileName;
  msg.targetName = targeted.targetName;
}

void ClientProxy1_11::writeList(const FileListMsg &msg)
{
  const bool hasCells = msg.selfCell.located;
  const auto located =
      std::any_of(msg.cells.begin(), msg.cells.end(), [](const FileCell &cell) { return cell.located; });
  if (!hasCells && !located) {
    ClientProxy1_10::writeList(msg);
    return;
  }
  deskflow::filetransfer::encodeListWithCells(*getStream(), msg);
}

bool ClientProxy1_11::isList(const uint8_t *code)
{
  return memcmp(code, kMsgFFileListCells, 4) == 0 || ClientProxy1_10::isList(code);
}

void ClientProxy1_11::readList(const uint8_t *code, FileListMsg &msg)
{
  if (memcmp(code, kMsgFFileListCells, 4) != 0) {
    ClientProxy1_10::readList(code, msg);
    return;
  }
  deskflow::filetransfer::decodeListWithCells(*getStream(), msg);
}

bool ClientProxy1_11::parseMessage(const uint8_t *code)
{
  if (memcmp(code, kMsgULocalInputActivity, 4) == 0) {
    LOG_DEBUG("received local input activity from \"%s\"", getName().c_str());
    m_server->onUpstreamLocalInputActivity(this);
    return true;
  }
  return ClientProxy1_10::parseMessage(code);
}
