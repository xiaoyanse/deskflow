/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiveEndpoint.h"

#include "FileSessionTestFakes.h"

#include <QString>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using filetransfer::FileFailure;
using filetransfer::FileReceiveEndpoint;
using filetransfer::ReceiveReports;

/**
 * @brief ReceiveFixture is an endpoint over a recording sink and a file in
 * memory, enabled unless told otherwise, with a clock the test turns. Every
 * report is written to events as "kind id ...".
 */
struct ReceiveFixture
{
  explicit ReceiveFixture(bool enabled = true)
      : endpoint(std::make_unique<FileReceiveEndpoint>(sink, file.factory(), [this] { return now; }))
  {
    ReceiveReports reports;
    reports.progress = [this](uint32_t id, uint64_t received, uint64_t total) {
      events.push_back("progress " + text(id, received, total));
    };
    reports.finished = [this](uint32_t id, const QString &name) {
      events.push_back("finished " + text(id) + " " + name.toStdString());
    };
    reports.cancelled = [this](uint32_t id) { events.push_back("cancelled " + text(id)); };
    reports.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      events.push_back("failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    reports.offerRefused = [this](uint32_t id, uint8_t answer, const QString &name) {
      events.push_back("refused " + text(id, answer) + " " + name.toStdString());
    };
    endpoint->setReports(reports);
    endpoint->setEnabled(enabled);
  }

  double now = 100.0;
  RecordingSink sink;
  MemoryFile file;
  std::unique_ptr<FileReceiveEndpoint> endpoint;
  std::vector<std::string> events;
};

} // namespace deskflow::test
