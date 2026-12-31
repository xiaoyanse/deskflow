/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "RealServerFixture.h"

#include "deskflow/MouseTypes.h"
#include "deskflow/ProtocolTypes.h"

#include <QTest>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.  The peers of the
//! fixture speak 1.11 and the reverse control feature is on, so the server
//! may end a session on a secondary.
namespace deskflow::test::secondary {

using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";
const std::string kRelease = "CREL";
const std::string kActivity = "UACT";

// Wire values of the local mode message
constexpr int32_t kModeWatch = 0;
constexpr int32_t kModeRelay = 1;

//! kReleaseAllButtons as the fixture reads it: a signed 16 bit value.
constexpr int32_t kWireAllButtons = -1;

//! The peers speak 1.11, so the server may send them the release message.
inline RealServerFixture::Options at1_11()
{
  RealServerFixture::Options options;
  options.peerMinorVersion = 11;
  return options;
}

//! The release mask of the mouse button \p button.
constexpr int32_t maskOf(ButtonID button)
{
  return static_cast<int32_t>(1u << button);
}

//! Every message \p peer got, in order.
inline std::vector<Message> takeAll(RealServerFixture &fixture, Peer peer)
{
  std::vector<Message> messages;
  Message message;
  while (fixture.takeMessage(peer, message)) {
    messages.push_back(message);
  }
  return messages;
}

inline std::vector<std::string> codesOf(const std::vector<Message> &messages)
{
  std::vector<std::string> codes;
  for (const auto &message : messages) {
    codes.push_back(message.code);
  }
  return codes;
}

inline bool contains(const std::vector<std::string> &codes, const std::string &code)
{
  return std::find(codes.begin(), codes.end(), code) != codes.end();
}

//! Position of \p code in \p codes, or -1.
inline int indexOf(const std::vector<std::string> &codes, const std::string &code)
{
  const auto it = std::find(codes.begin(), codes.end(), code);
  return it == codes.end() ? -1 : static_cast<int>(it - codes.begin());
}

//! True when \p peer got exactly one release message, carrying \p wireMask,
//! and nothing else.
inline bool gotOnlyRelease(RealServerFixture &fixture, Peer peer, int32_t wireMask)
{
  const std::vector<Message> messages = takeAll(fixture, peer);
  return messages.size() == 1 && messages.at(0).code == kRelease &&
         messages.at(0).values == std::vector<int32_t>{wireMask};
}

//! True when \p peer got the local mode and nothing else.
inline bool gotOnlyMode(RealServerFixture &fixture, Peer peer, int32_t mode)
{
  const std::vector<Message> messages = takeAll(fixture, peer);
  return messages.size() == 1 && messages.at(0).code == kLocalMode &&
         messages.at(0).values == std::vector<int32_t>{mode};
}

//! How many release messages carrying \p wireMask are among \p messages.
inline int countRelease(const std::vector<Message> &messages, int32_t wireMask)
{
  return static_cast<int>(std::count_if(messages.begin(), messages.end(), [wireMask](const Message &message) {
    return message.code == kRelease && message.values == std::vector<int32_t>{wireMask};
  }));
}

//! True when \p peer got one release message carrying \p wireMask, and it
//! was not left, entered or told a local mode.  A cursor that is warped on
//! the computer it stays on is sent a mouse move, which is not under test.
inline bool gotReleaseWithoutALeave(RealServerFixture &fixture, Peer peer, int32_t wireMask)
{
  const std::vector<Message> messages = takeAll(fixture, peer);
  const std::vector<std::string> codes = codesOf(messages);
  return countRelease(messages, wireMask) == 1 && !contains(codes, kLeave) && !contains(codes, kEnter) &&
         !contains(codes, kLocalMode);
}

inline bool gotNothing(RealServerFixture &fixture, Peer peer)
{
  return takeAll(fixture, peer).empty();
}

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
inline void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

inline void mouseButton(RealServerFixture &fixture, Peer peer, ButtonID button, bool press)
{
  fixture.sendUpstream(peer, press ? kMsgUMouseDown : kMsgUMouseUp, static_cast<int8_t>(button));
}

//! A key of \p peer goes down on the computer the cursor is on.
inline void sendKey(RealServerFixture &fixture, Peer peer)
{
  const std::string lang = "de";
  fixture.sendUpstream(peer, kMsgUKeyDown, int32_t(97), int32_t(0), int32_t(38), &lang);
}

inline void sendActivity(RealServerFixture &fixture, Peer peer)
{
  fixture.sendUpstream(peer, kMsgULocalInputActivity);
}

//! A takes control where the cursor is, on S, and moves the cursor down to B.
//! What A and B got on the way is dropped.
inline void letAControlOnB(RealServerFixture &fixture)
{
  // A is right of S and comes in through its left edge
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int32_t(-500), int32_t(900));
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.activeComputer() == std::string("B"));
}

//! The cursor of S, which is on a computer below S, enters the bottom edge of
//! S, so the computer under the cursor stays the target.
inline void hitBottomEdgeOfServer(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
}

//! S forwards control to B: the cursor is on B with no session.  What B got
//! is left unread.
inline void letServerForwardToB(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  hitBottomEdgeOfServer(fixture);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.activeComputer() == std::string("B"));
}

//! S's own cursor leaves its bottom edge and enters it again.
inline void reenterBottomEdgeOfServer(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 100);
  hitBottomEdgeOfServer(fixture);
}

} // namespace deskflow::test::secondary
