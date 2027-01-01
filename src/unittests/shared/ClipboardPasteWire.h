/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "FileMessageWire.h"

#include "deskflow/Clipboard.h"
#include "deskflow/ClipboardChunk.h"
#include "deskflow/ClipboardTypes.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"

#include <QByteArray>

#include <memory>
#include <string>

//! Test support code; not part of any shipped library.
namespace deskflow::test::paste {

using clipboardpaste::FileRef;
using clipboardpaste::FileRefEntry;

//! A reference of two files, one with a name that is not plain ASCII.
inline FileRef sampleRef()
{
  FileRef ref;
  ref.token.fill(0x5a);
  ref.entries.push_back(FileRefEntry{"report.txt", 1200});
  ref.entries.push_back(FileRefEntry{"\xe8\xae\xa1\xe5\x88\x92.docx", 0x100000001ull});
  return ref;
}

//! The body of sampleRef() as the format carries it.
inline std::string sampleBody()
{
  return clipboardpaste::encodeFileRef(sampleRef());
}

//! Marshalled clipboard data: \p text as Text and \p fileRef as FileRef; an
//! empty one is left out. Time 7 is the timestamp.
inline std::string marshalled(const std::string &text, const std::string &fileRef)
{
  Clipboard clipboard;
  clipboard.open(7);
  clipboard.empty();
  if (!text.empty()) {
    clipboard.add(IClipboard::Format::Text, text);
  }
  if (!fileRef.empty()) {
    clipboard.add(IClipboard::Format::FileRef, fileRef);
  }
  clipboard.close();
  return clipboard.marshall();
}

//! \p data as the DCLP chunks of clipboard \p id carry it.
inline std::string clipboardWire(ClipboardID id, const std::string &data)
{
  WireStream stream;
  ClipboardChunk::send(&stream, ClipboardChunk::start(id, 0, std::to_string(data.size())));
  ClipboardChunk::send(&stream, ClipboardChunk::data(id, 0, data));
  ClipboardChunk::send(&stream, ClipboardChunk::end(id, 0));
  return stream.takeWritten();
}

//! The DCLP payload of \p bytes, read back one message at a time.
inline std::string clipboardPayload(const std::string &bytes)
{
  MemoryStream stream;
  stream.push(bytes);
  std::string payload;
  uint8_t code[4];
  while (stream.read(code, 4) == 4) {
    ClipboardID id = 0;
    uint32_t seq = 0;
    uint8_t mark = 0;
    std::string chunk;
    if (ProtocolUtil::readf(&stream, kMsgDClipboard + 4, &id, &seq, &mark, &chunk) && mark == ChunkType::DataChunk) {
      payload += chunk;
    }
  }
  return payload;
}

//! The clipboard a peer received in \p bytes, which must be DCLP messages.
//! Held by pointer: a Clipboard cannot be copied.
inline std::unique_ptr<Clipboard> receivedClipboard(const std::string &bytes)
{
  auto clipboard = std::make_unique<Clipboard>();
  clipboard->unmarshall(clipboardPayload(bytes), 0);
  clipboard->open(0);
  return clipboard;
}

//! Whether \p bytes holds the token bytes of sampleRef(), which stand for no
//! other field of the wire.
inline bool carriesToken(const std::string &bytes)
{
  return bytes.find(std::string(16, '\x5a')) != std::string::npos;
}

//! Whether the stream bytes \p bytes begin with the code \p code.
inline bool beginsWith(const std::string &bytes, const char *code)
{
  return bytes.compare(0, 4, code) == 0;
}

//! The stream bytes \p raw.
inline std::string bytes(const QByteArray &raw)
{
  return std::string(raw.constData(), static_cast<size_t>(raw.size()));
}

//! A Clipboard that holds \p text and \p fileRef like marshalled().
inline std::unique_ptr<Clipboard> makeClipboard(const std::string &text, const std::string &fileRef)
{
  auto clipboard = std::make_unique<Clipboard>();
  clipboard->unmarshall(marshalled(text, fileRef), 0);
  return clipboard;
}

} // namespace deskflow::test::paste
