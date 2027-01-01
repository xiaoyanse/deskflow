# SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
# SPDX-License-Identifier: MIT

add_subdirectory(config)
add_subdirectory(core)

create_test(
  NAME LoggerTests
  DEPENDS gui
  SOURCE LoggerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME CoreIpcClientTests
  DEPENDS gui
  SOURCE CoreIpcClientTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME FileTransferControllerTests
  DEPENDS gui
  SOURCE FileTransferControllerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME FileTransferNotifierTests
  DEPENDS gui
  SOURCE FileTransferNotifierTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME FileReceivePromptTests
  DEPENDS gui
  SOURCE FileReceivePromptTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME FileReceivePromptQueueTests
  DEPENDS gui
  SOURCE FileReceivePromptQueueTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME FileTransferSettingsBridgeTests
  DEPENDS gui
  SOURCE FileTransferSettingsBridgeTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME CoreProcessTests
  DEPENDS gui
  SOURCE CoreProcessTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME DropTargetLayoutTests
  DEPENDS gui
  SOURCE DropTargetLayoutTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME DropTargetMapTests
  DEPENDS gui
  SOURCE DropTargetMapTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME DropWindowMapTests
  DEPENDS gui
  SOURCE DropWindowMapTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
target_sources(DropWindowMapTests PRIVATE DropWindowMapTestSupport.cpp)

create_test(
  NAME DropWindowClaimTests
  DEPENDS gui
  SOURCE DropWindowClaimTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
target_sources(DropWindowClaimTests PRIVATE DropWindowMapTestSupport.cpp)

create_test(
  NAME TransferHistoryTests
  DEPENDS gui
  SOURCE TransferHistoryTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
target_sources(TransferHistoryTests PRIVATE DropWindowMapTestSupport.cpp)

create_test(
  NAME TransferCenterWindowTests
  DEPENDS gui
  SOURCE TransferCenterWindowTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
target_sources(TransferCenterWindowTests PRIVATE DropWindowMapTestSupport.cpp)

create_test(
  NAME DropWindowPlacementTests
  DEPENDS gui
  SOURCE DropWindowPlacementTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME SettingsDialogBidirectionalTests
  DEPENDS gui
  SOURCE SettingsDialogBidirectionalTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME DropWindowPauseTests
  DEPENDS gui
  SOURCE DropWindowPauseTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME SwitchNoticeControllerTests
  DEPENDS gui
  SOURCE SwitchNoticeControllerTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME SettingsDialogSwitchNoticeTests
  DEPENDS gui
  SOURCE SettingsDialogSwitchNoticeTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
create_test(
  NAME SettingsDialogPasteTests
  DEPENDS gui
  SOURCE SettingsDialogPasteTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)

create_test(
  NAME ConnectionPanelTests
  DEPENDS gui
  SOURCE ConnectionPanelTests.cpp
  WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/src/lib/gui"
)
