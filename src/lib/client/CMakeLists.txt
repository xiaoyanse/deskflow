# SPDX-FileCopyrightText: (C) 2024, 2026 Chris Rizzitello <sithlord48@gmail.com>
# SPDX-FileCopyrightText: (C) 2012 - 2024 Symless Ltd
# SPDX-FileCopyrightText: (C) 2009 - 2012 Nick Bolton
# SPDX-License-Identifier: MIT

add_library(client STATIC
  Client.cpp
  Client.h
  ServerProxy.cpp
  ServerProxy.h
  ServerProxy1_7.cpp
  ServerProxy1_7.h
  ServerProxy1_8.cpp
  ServerProxy1_8.h
  ServerProxy1_9.cpp
  ServerProxy1_9.h
  ServerProxy1_10.cpp
  ServerProxy1_10.h
  ServerProxy1_11.cpp
  ServerProxy1_11.h
  ServerProxy1_12.cpp
  ServerProxy1_12.h
  FileTransferConnection.h
  FileTransferCoreBinding.cpp
  FileTransferCoreBinding.h
  FileTransferIpcBridge.cpp
  FileTransferIpcBridge.h
  FileTransferLedger.cpp
  FileTransferLedger.h
  FileTransferManager.cpp
  FileTransferManager.h
  FileTransferProductDeps.cpp
  FileTransferProductDeps.h
  FileTransferReporter.cpp
  FileTransferReporter.h
  UpstreamInput.cpp
  UpstreamInput.h
)

target_link_libraries(client PUBLIC common)

# The product file-transfer assembly in this library uses the engine of the app library.
if(UNIX AND NOT APPLE)
  target_link_libraries(client PRIVATE app)
endif()
