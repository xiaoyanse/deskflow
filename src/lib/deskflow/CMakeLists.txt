# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-FileCopyrightText: (C) 2024 - 2026 Chris Rizzitello <sithlord48@gmail.com>
# SPDX-FileCopyrightText: (C) 2012 - 2025 Symless Ltd
# SPDX-FileCopyrightText: (C) 2009 - 2012 Nick Bolton
# SPDX-License-Identifier: MIT

set(lib_name app)

# arch
if(WIN32)
  set(PLATFORM_CODE
    win32/AppUtilWindows.cpp
    win32/AppUtilWindows.h
  )
elseif(UNIX)
  set(PLATFORM_CODE
    unix/AppUtilUnix.cpp
    unix/AppUtilUnix.h
    unix/DeskflowXkbKeyboard.cpp
    unix/DeskflowXkbKeyboard.h
    unix/ISO639Table.h
    unix/XkbLayoutsParser.cpp
    unix/XkbLayoutsParser.h
  )
endif()

add_library(${lib_name} STATIC ${PLATFORM_CODE}
  App.cpp
  App.h
  AppUtil.cpp
  AppUtil.h
  Chunk.cpp
  Chunk.h
  ClientApp.cpp
  ClientApp.h
  ClipboardTypes.h
  Clipboard.cpp
  Clipboard.h
  ClipboardChunk.cpp
  ClipboardChunk.h
  filetransfer/FileNames.cpp
  filetransfer/FileNames.h
  filetransfer/FileMessages.cpp
  filetransfer/FileMessages.h
  filetransfer/FileSender.cpp
  filetransfer/FileSender.h
  filetransfer/FileSettings.cpp
  filetransfer/FileSettings.h
  filetransfer/SendThrottle.cpp
  filetransfer/SendThrottle.h
  filetransfer/FileReceiver.cpp
  filetransfer/FileReceiver.h
  filetransfer/FileTransferWorker.cpp
  filetransfer/FileTransferWorker.h
  filetransfer/FileAskGate.cpp
  filetransfer/FileAskGate.h
  filetransfer/FileEncodedMessages.h
  filetransfer/FileMessageRouter.h
  filetransfer/FileMessageSink.h
  filetransfer/FileSessionTypes.h
  filetransfer/FileSendEngine.h
  filetransfer/FileSendEndpoint.cpp
  filetransfer/FileSendEndpoint.h
  filetransfer/FileWorkerSendEngine.cpp
  filetransfer/FileWorkerSendEngine.h
  filetransfer/FileEventQueueSendEngine.cpp
  filetransfer/FileEventQueueSendEngine.h
  filetransfer/FileReceiveEndpoint.cpp
  filetransfer/FileReceiveEndpoint.h
  filetransfer/FileReadSource.cpp
  filetransfer/FileReadSource.h
  filetransfer/FileReceiveDir.cpp
  filetransfer/FileReceiveDir.h
  filetransfer/FileReceiveSink.cpp
  filetransfer/FileReceiveSink.h
  Computer.cpp
  Computer.h
  DeskflowException.cpp
  DeskflowException.h
  DisplayException.cpp
  DisplayException.h
  DisplayInvalidException.h
  EdgeZone.cpp
  EdgeZone.h
  IApp.h
  IClient.h
  IClipboard.cpp
  IClipboard.h
  IComputer.h
  IKeyState.cpp
  IKeyState.h
  IPlatformComputer.h
  IPrimaryComputer.cpp
  IPrimaryComputer.h
  IScreenSaver.h
  ISecondaryComputer.h
  KeyTypes.cpp
  KeyTypes.h
  KeyMap.cpp
  KeyMap.h
  KeyState.cpp
  KeyState.h
  MouseTypes.h
  OptionTypes.h
  PacketStreamFilter.cpp
  PacketStreamFilter.h
  PlatformComputer.cpp
  PlatformComputer.h
  ProtocolTypes.cpp
  ProtocolTypes.h
  ProtocolUtil.cpp
  ProtocolUtil.h
  ServerApp.cpp
  ServerApp.h
  StreamChunker.cpp
  StreamChunker.h
  KeyboardLayoutManager.cpp
  KeyboardLayoutManager.h
  ipc/IpcServer.cpp
  ipc/IpcServer.h
  ipc/DaemonIpcServer.cpp
  ipc/DaemonIpcServer.h
  ipc/CoreIpc.cpp
  ipc/CoreIpc.h
  ipc/CoreIpcServer.cpp
  ipc/CoreIpcServer.h
  ipc/SwitchNoticeIpc.cpp
  ipc/SwitchNoticeIpc.h
  ../server/ServerFilePeer.cpp
  ../server/ServerFilePeer.h
  ../server/ServerFileRelay.cpp
  ../server/ServerFileRelay.h
  ../server/ServerFileTransferRelay.cpp
  ../server/ServerFileTransferManager.cpp
  ../server/ServerFileTransferManager.h
  ../server/ServerFileTransferAsk.cpp
  ../server/ServerFileTransferReports.cpp
  ../server/ServerFileWords.cpp
  ../server/ServerFileWords.h
  ../server/ServerFileTransferGlue.cpp
  ../server/ServerFileTransferGlue.h
  ../server/ServerFileLayout.cpp
  ../server/ServerFileLayout.h
  ../server/ServerFileTransferProduct.cpp
)

target_link_libraries(${lib_name}
  PUBLIC
    common
    Qt6::Network
  PRIVATE
    platform
)

if(UNIX AND NOT APPLE)
  target_link_libraries(${lib_name} PRIVATE server)
endif()
