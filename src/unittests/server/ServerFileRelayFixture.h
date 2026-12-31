/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "../deskflow/ServerFileTransferManagerFixture.h"
#include "../shared/FileMessageWire.h"
#include "RealServerFixture.h"
#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "server/ClientProxy1_10.h"
#include "server/Server.h"
#include "server/ServerFileTransferGlue.h"

#include <QString>

#include <cstdint>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test::relay {

using namespace ::deskflow::filetransfer;
using namespace ::deskflow::server;

const std::string Body = "abcde";
const QString Path = QString("c:/drop/demo.txt");
const QString OtherPath = QString("c:/drop/other.txt");
//! The secondary computers of the wired fixture are named A and B.
const QString PeerA = QString("A");
const QString PeerB = QString("B");

std::vector<uint8_t> asBytes(const std::string &text)
{
  return std::vector<uint8_t>(text.begin(), text.end());
}

//! A body of @p chunks whole chunks, with a pattern in it.
std::string chunks(size_t chunks)
{
  std::string body;
  for (size_t i = 0; i < chunks * MaxChunkBytes; ++i) {
    body.push_back(static_cast<char>('a' + i % 26));
  }
  return body;
}

//! How many times \p code is among the codes of \p codes.
size_t occurrences(const std::string &codes, const std::string &code)
{
  size_t count = 0;
  for (auto at = codes.find(code); at != std::string::npos; at = codes.find(code, at + code.size())) {
    ++count;
  }
  return count;
}

//! The body of every chunk in the RecordingSink of \p codes, in order.
template <typename Sink> std::string chunkBodies(const Sink &sink)
{
  const auto codes = sink.codes();
  std::string body;
  for (size_t i = 0; i < sink.count(); ++i) {
    if (codes.compare(i * 5, 4, "FTCH") == 0) {
      body += sink.template at<FileChunkMsg>(i).data;
    }
  }
  return body;
}

/**
 * @brief at is message \p index of \p sink as \p Msg, by its fields; a
 * default one when there is none or it is of another type, so that a test
 * fails on its comparison instead of throwing.
 */
template <typename Msg> Msg at(const RecordingSink &sink, size_t index)
{
  if (index >= sink.count()) {
    return Msg{};
  }
  try {
    return sink.at<Msg>(index);
  } catch (const std::exception &) {
    return Msg{};
  }
}

/**
 * @brief bodyIn is what landed in \p world as \p name, empty when nothing
 * did, so that a test fails on its comparison instead of throwing.
 */
inline std::string bodyIn(const ManagerWorld &world, const std::string &name)
{
  const auto found = world.contents.find(name);
  return found == world.contents.end() ? std::string() : found->second;
}

/**
 * @brief takeInto takes the message of type \p Msg at the start of \p bytes
 * when its code is \p code, leaves the rest, and hands it to \p send.
 */
template <typename Msg>
bool takeInto(std::string &bytes, const char *code, FileMessageSink &sink, void (FileMessageSink::*send)(const Msg &))
{
  if (!isMessage(code, bytes)) {
    return false;
  }
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  Msg msg;
  decode(stream, msg);
  bytes.erase(0, bytes.size() - stream.getSize());
  (sink.*send)(msg);
  return true;
}

/**
 * @brief sendAll hands every file message in \p bytes to \p sink, in order,
 * as a peer takes what arrived together.
 * @return how many were handed over.
 */
inline size_t sendAll(std::string bytes, FileMessageSink &sink)
{
  using Sink = FileMessageSink;
  size_t sent = 0;
  while (!bytes.empty()) {
    const auto before = bytes.size();
    takeInto(bytes, kMsgFFileOffer, sink, &Sink::sendFileOffer) ||
        takeInto(bytes, kMsgFFileAccept, sink, &Sink::sendFileAccept) ||
        takeInto(bytes, kMsgFFileQuery, sink, &Sink::sendFileQuery) ||
        takeInto(bytes, kMsgFFileList, sink, &Sink::sendFileList) ||
        takeInto(bytes, kMsgFSwitchPause, sink, &Sink::sendSwitchPause) ||
        takeInto(bytes, kMsgFWindowUpdate, sink, &Sink::sendWindowUpdate) ||
        takeInto(bytes, kMsgFFileCancel, sink, &Sink::sendFileCancel) ||
        takeInto(bytes, kMsgFFileChunk, sink, &Sink::sendFileChunk) ||
        takeInto(bytes, kMsgFFileAck, sink, &Sink::sendFileAck) ||
        takeInto(bytes, kMsgFFileDataEnd, sink, &Sink::sendFileDataEnd) ||
        takeInto(bytes, kMsgFFileResult, sink, &Sink::sendFileResult);
    if (bytes.size() == before) {
      break;
    }
    ++sent;
  }
  return sent;
}

/**
 * @brief takeMessage takes the message at the start of \p bytes when it has
 * the code \p code, and leaves the rest. It throws when another message came
 * first or none did, which fails the test.
 */
template <typename Msg> Msg takeMessage(std::string &bytes, const char *code)
{
  if (!isMessage(code, bytes)) {
    throw std::runtime_error(std::string("expected a message with the code ") + code);
  }
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  Msg msg;
  decode(stream, msg);
  bytes.erase(0, bytes.size() - stream.getSize());
  return msg;
}

/**
 * @brief SilentSink is an outlet that takes every message and keeps none.
 */
class SilentSink : public FileMessageSink
{
public:
  void sendFileOffer(const FileOfferMsg &) override
  {
  }
  void sendFileAccept(const FileAcceptMsg &) override
  {
  }
  void sendFileQuery(const FileQueryMsg &) override
  {
  }
  void sendFileList(const FileListMsg &) override
  {
  }
  void sendSwitchPause(const SwitchPauseMsg &) override
  {
  }
  void sendWindowUpdate(const WindowUpdateMsg &) override
  {
  }
  void sendFileCancel(const FileCancelMsg &) override
  {
  }
  void sendFileChunk(const FileChunkMsg &) override
  {
  }
  void sendFileAck(const FileAckMsg &) override
  {
  }
  void sendFileDataEnd(const FileDataEndMsg &) override
  {
  }
  void sendFileResult(const FileResultMsg &) override
  {
  }
};

/**
 * @brief ToRouter hands every message to the router of one peer of the
 * primary: it stands where the stream of that peer is. An offer carries the
 * target, as the proxy of a 1.11 peer reads it.
 */
class ToRouter : public SilentSink
{
public:
  explicit ToRouter(ClientProxyFileMessages &router) : m_router(router)
  {
  }

  void sendFileOffer(const FileOfferMsg &msg) override
  {
    auto offer = msg;
    offer.targetName = offerTarget;
    m_router.fileOffer(offer);
  }
  void sendFileAccept(const FileAcceptMsg &msg) override
  {
    m_router.fileAccept(msg);
  }
  void sendWindowUpdate(const WindowUpdateMsg &msg) override
  {
    m_router.windowUpdate(msg);
  }
  void sendFileCancel(const FileCancelMsg &msg) override
  {
    m_router.fileCancel(msg);
  }
  void sendFileChunk(const FileChunkMsg &msg) override
  {
    m_router.fileChunk(msg);
  }
  void sendFileAck(const FileAckMsg &msg) override
  {
    m_router.fileAck(msg);
  }
  void sendFileDataEnd(const FileDataEndMsg &msg) override
  {
    m_router.fileDataEnd(msg);
  }
  void sendFileResult(const FileResultMsg &msg) override
  {
    m_router.fileResult(msg);
  }

  std::string offerTarget;

private:
  ClientProxyFileMessages &m_router;
};

/**
 * @brief WiredServer is a real server on 1.11 proxies with the glue behind
 * it. The glue takes its files and its reports from a ManagerWorld, which is
 * otherwise unused: its own manager gets nothing.
 */
struct WiredServer
{
  explicit WiredServer()
  {
    RealServerFixture::Options options;
    options.peerMinorVersion = 11;
    fixture = std::make_unique<RealServerFixture>(options);
    // the switch pause and the sides belong to the real server here
    auto environment = world.environment();
    environment.setSwitchPaused = nullptr;
    environment.neighbourSides = nullptr;
    glue = std::make_unique<ServerFileTransferGlue>(fixture->events(), QString("s"), environment);
    glue->attach(fixture->server());
  }

  //! enable turns the feature on with a receive folder.
  void enable()
  {
    FileSettings settings;
    settings.enabled = true;
    settings.receiveDir = QString("receive");
    glue->applySettings(settings);
  }

  ManagerWorld world;
  std::unique_ptr<RealServerFixture> fixture;
  std::unique_ptr<ServerFileTransferGlue> glue;
};

//! An offer of \p size bytes of notes.txt for the screen \p target.
FileTargetedOfferMsg offerTo(uint32_t id, uint64_t size, const std::string &target)
{
  const auto words = splitFileSize(size);
  return FileTargetedOfferMsg{id, words.first, words.second, "notes.txt", target};
}
} // namespace deskflow::test::relay
