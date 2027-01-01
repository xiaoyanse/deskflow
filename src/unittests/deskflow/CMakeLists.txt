# SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
# SPDX-License-Identifier: MIT

if(WIN32)
  set(extra_libs platform version)
endif()

create_test(
  NAME ClipboardTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardChunksTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardChunksTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME EdgeZoneTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE EdgeZoneTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileNamesTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE FileNamesTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteCodecTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteCodecTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME CopiedFileListTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE CopiedFileListTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteFeatureTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteFeatureTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteRefTableTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteRefTableTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteSourceTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteSourceTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteFileOpenTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteFileOpenTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteWaiterTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteWaiterTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ClipboardPasteReceiverTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ClipboardPasteReceiverTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileMessagesTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileMessagesTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileSettingsTests
  DEPENDS app
  LIBS base
  SOURCE FileSettingsTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME FileReadSourceTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReadSourceTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME FileReceiveDirTests
  DEPENDS app
  LIBS base
  SOURCE FileReceiveDirTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME FileReceiveSinkTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReceiveSinkTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME FileSenderTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileSenderTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME SendThrottleTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE SendThrottleTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileReceiverTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReceiverTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileReceiverWindowTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReceiverWindowTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileTransferWorkerTests
  DEPENDS app
  LIBS arch base io ${extra_libs} Qt6::Core
  SOURCE FileTransferWorkerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileEventQueueSendEngineTests
  DEPENDS app
  LIBS arch mt base io ${extra_libs} Qt6::Core
  SOURCE FileEventQueueSendEngineTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME FileReceiveEndpointTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReceiveEndpointTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileSendEndpointTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileSendEndpointTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileReceiveFailureTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileReceiveFailureTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileSendFailureTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileSendFailureTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME FileMessageRouterTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileMessageRouterTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ServerFileTransferManagerTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ServerFileTransferManagerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
target_sources(ServerFileTransferManagerTests PRIVATE ServerFileTransferManagerFixture.cpp)

create_test(
  NAME ServerFileTransferAskTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ServerFileTransferAskTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
target_sources(ServerFileTransferAskTests PRIVATE ServerFileTransferManagerFixture.cpp)

create_test(
  NAME ServerFileTransferPlacesTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE ServerFileTransferPlacesTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
target_sources(ServerFileTransferPlacesTests PRIVATE ServerFileTransferManagerFixture.cpp)

create_test(
  NAME FileAskGateTests
  DEPENDS app
  LIBS arch base io ${extra_libs}
  SOURCE FileAskGateTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME ServerFileTransferGlueTests
  DEPENDS app
  LIBS arch mt server net platform base io Qt6::Network Qt6::Core ${extra_libs}
  SOURCE ServerFileTransferGlueTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
target_sources(ServerFileTransferGlueTests PRIVATE ServerFileTransferManagerFixture.cpp)

create_test(
  NAME FileWorkerSendEngineTests
  DEPENDS app
  LIBS arch base io ${extra_libs} Qt6::Core
  SOURCE FileWorkerSendEngineTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME IKeyStateTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE IKeyStateTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME KeyMapTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE KeyMapTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME KeyStateTests
  DEPENDS app
  LIBS arch base mt ${extra_libs}
  SOURCE KeyStateTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME KeyStateHoldTests
  DEPENDS app
  LIBS arch base mt ${extra_libs}
  SOURCE KeyStateHoldTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
target_sources(KeyStateHoldTests PRIVATE FakeKeyState.cpp ../server/FakePlatformComputer.cpp)

create_test(
  NAME KeyboardLayoutManagerTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE KeyboardLayoutManagerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME LocalModeTests
  DEPENDS app
  LIBS arch base ${extra_libs}
  SOURCE LocalModeTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

create_test(
  NAME IpcServerTests
  DEPENDS app
  LIBS base Qt::Network
  SOURCE IpcServerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
create_test(
  NAME CoreIpcCommandTests
  DEPENDS app
  LIBS base gui Qt::Network
  SOURCE CoreIpcCommandTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)

if(BUILD_X11_SUPPORT)
  create_test(
    NAME XkbLayoutParserTests
    DEPENDS app
    LIBS arch base ${extra_libs}
    SOURCE XkbLayoutParserTests.cpp
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
  )
endif()

if(BUILD_X11_SUPPORT AND UNIX AND NOT APPLE)
  create_test(
    NAME X11CopiedFilesTests
    DEPENDS app
    LIBS arch base io platform
    SOURCE X11CopiedFilesTests.cpp
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/unittests/deskflow"
  )
endif()

create_test(
  NAME SwitchNoticeIpcTests
  DEPENDS app
  LIBS base server Qt::Network
  SOURCE SwitchNoticeIpcTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/deskflow"
)
