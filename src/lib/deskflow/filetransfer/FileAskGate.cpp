/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileAskGate.h"

#include <algorithm>
#include <utility>

namespace deskflow::filetransfer {

namespace {

//! isRequest tells whether \p request is the one looked for.
bool isRequest(const AskRequest &request, const void *key, uint32_t wireId)
{
  return request.key == key && request.offer.transferId == wireId;
}

} // namespace

FileAskGate::FileAskGate(Clock clock, double timeoutSeconds)
    : m_clock(std::move(clock)),
      m_timeoutSeconds(timeoutSeconds)
{
}

size_t FileAskGate::size() const
{
  return m_requests.size();
}

bool FileAskGate::full() const
{
  return m_requests.size() >= MaxPendingAsks;
}

bool FileAskGate::holds(const void *key, uint32_t wireId) const
{
  return std::any_of(m_requests.begin(), m_requests.end(), [key, wireId](const AskRequest &request) {
    return isRequest(request, key, wireId);
  });
}

bool FileAskGate::hold(const void *key, quint32 guiId, const FileOfferMsg &msg, std::function<void()> accept)
{
  if (m_requests.size() >= MaxPendingAsks) {
    return false;
  }
  AskRequest request;
  request.key = key;
  request.guiId = guiId;
  request.accept = std::move(accept);
  request.offer = msg;
  request.deadline = m_clock() + m_timeoutSeconds;
  m_requests.push_back(std::move(request));
  return true;
}

std::optional<AskRequest> FileAskGate::reply(quint32 guiId)
{
  const auto found = std::find_if(
      m_requests.begin(), m_requests.end(), [guiId](const AskRequest &request) { return request.guiId == guiId; }
  );
  if (found == m_requests.end()) {
    return std::nullopt;
  }
  auto request = std::move(*found);
  m_requests.erase(found);
  return request;
}

std::optional<AskRequest> FileAskGate::takeWire(const void *key, uint32_t wireId)
{
  const auto found = std::find_if(m_requests.begin(), m_requests.end(), [key, wireId](const AskRequest &request) {
    return isRequest(request, key, wireId);
  });
  if (found == m_requests.end()) {
    return std::nullopt;
  }
  auto request = std::move(*found);
  m_requests.erase(found);
  return request;
}

std::vector<AskRequest> FileAskGate::takeOf(const void *key)
{
  std::vector<AskRequest> taken;
  for (auto it = m_requests.begin(); it != m_requests.end();) {
    if (it->key == key) {
      taken.push_back(std::move(*it));
      it = m_requests.erase(it);
    } else {
      ++it;
    }
  }
  return taken;
}

std::vector<AskRequest> FileAskGate::expire()
{
  const auto now = m_clock();
  std::vector<AskRequest> taken;
  for (auto it = m_requests.begin(); it != m_requests.end();) {
    if (it->deadline <= now) {
      taken.push_back(std::move(*it));
      it = m_requests.erase(it);
    } else {
      ++it;
    }
  }
  return taken;
}

} // namespace deskflow::filetransfer
