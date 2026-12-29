/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileSendEndpoint.h"

#include "FileSessionTestFakes.h"

#include <QString>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using filetransfer::FileFailure;
using filetransfer::FileSendEndpoint;
using filetransfer::SendReports;

constexpr uint32_t FirstId = 1;
constexpr uint16_t TwoChunks = 2;

//! Forty bytes that come back from the source one byte at a time.
inline const std::string Long = "0123456789012345678901234567890123456789";

/**
 * @brief SendFixture is an endpoint over a recording sink, enabled, with
 * engines that run on the calling thread and a clock the test turns. Every
 * report is written to events as "kind id ...".
 */
struct SendFixture
{
  SendFixture()
      : endpoint(std::make_unique<FileSendEndpoint>(sink, fakeEngineFactory([this] { return now; }, &engines), [this] {
          return now;
        }))
  {
    SendReports reports;
    reports.progress = [this](uint32_t id, uint64_t acked, uint64_t total) {
      events.push_back("progress " + text(id, acked, total));
    };
    reports.finished = [this](uint32_t id, const QString &name) {
      events.push_back("finished " + text(id) + " " + name.toStdString());
    };
    reports.cancelled = [this](uint32_t id) { events.push_back("cancelled " + text(id)); };
    reports.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      events.push_back("failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    endpoint->setReports(reports);
    endpoint->setEnabled(true);
  }

  //! send offers the whole @p body, read back in pieces of @p piece bytes.
  bool send(const std::string &body, uint32_t piece = filetransfer::MaxChunkBytes, const QString &name = "notes.txt")
  {
    return endpoint->sendFile(name, body.size(), sourceOf(body, piece));
  }

  //! accept lets the peer take the offer with @p credit chunks of credit.
  void accept(uint16_t credit = filetransfer::DefaultCredit)
  {
    endpoint->onAccept({endpoint->transferId(), filetransfer::AnswerAccept, credit});
  }

  double now = 100.0;
  RecordingSink sink;
  std::unique_ptr<FileSendEndpoint> endpoint;
  size_t engines = 0;
  std::vector<std::string> events;
};

} // namespace deskflow::test
