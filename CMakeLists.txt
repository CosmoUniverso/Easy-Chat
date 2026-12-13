cmake_minimum_required(VERSION 3.24)
project(EChat VERSION 0.12.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Widgets Network Bluetooth Sql LinguistTools)

if (MSVC)
    add_compile_options(/utf-8)
endif()

set(MSQUIC_INCLUDE_DIR "" CACHE PATH "Directory containing msquic.h")
set(MSQUIC_LIBRARY "" CACHE FILEPATH "Path to the MsQuic library")

find_package(msquic CONFIG QUIET)
if (TARGET msquic)
    set(ECHAT_MSQUIC_TARGET msquic)
    set(ECHAT_HAVE_MSQUIC 1)
else()
    if (NOT MSQUIC_INCLUDE_DIR)
        find_path(MSQUIC_INCLUDE_DIR NAMES msquic.h)
    endif()
    if (NOT MSQUIC_LIBRARY)
        find_library(MSQUIC_LIBRARY NAMES msquic libmsquic)
    endif()
    if (MSQUIC_INCLUDE_DIR AND MSQUIC_LIBRARY)
        add_library(echat_msquic UNKNOWN IMPORTED)
        set_target_properties(echat_msquic PROPERTIES
            IMPORTED_LOCATION "${MSQUIC_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${MSQUIC_INCLUDE_DIR}")
        set(ECHAT_MSQUIC_TARGET echat_msquic)
        set(ECHAT_HAVE_MSQUIC 1)
    else()
        set(ECHAT_HAVE_MSQUIC 0)
        message(WARNING "MsQuic not found: EChat will build with LAN TCP fallback only")
    endif()
endif()

find_package(unofficial-sodium CONFIG QUIET)
if (TARGET unofficial-sodium::sodium)
    set(ECHAT_SODIUM_TARGET unofficial-sodium::sodium)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
    set(ECHAT_SODIUM_TARGET PkgConfig::SODIUM)
endif()

set(ECHAT_CORE_SOURCES
    src/core/Types.h
    src/core/Protocol.h
    src/core/Protocol.cpp
    src/core/PeerManager.h
    src/core/PeerManager.cpp
    src/core/ConversationManager.h
    src/core/ConversationManager.cpp
    src/crypto/CryptoEngine.h
    src/crypto/CryptoEngine.cpp
    src/storage/Database.h
    src/storage/Database.cpp
    src/transport/Transport.h
    src/transport/BuiltinTransports.h
    src/transport/internet/RelayWire.h
    src/transport/TransportManager.h
    src/transport/TransportManager.cpp
    src/transport/bluetooth/BluetoothTransport.h
    src/transport/bluetooth/BluetoothTransport.cpp
    src/transport/lan/LanTransport.h
    src/transport/lan/LanTransport.cpp
    src/transport/lan/QuicEndpoint.h
    src/transport/lan/QuicEndpoint.cpp
    src/transport/internet/RelayTransport.h
    src/transport/internet/RelayTransport.cpp
)

add_library(echat_core STATIC ${ECHAT_CORE_SOURCES})
target_include_directories(echat_core PUBLIC src)
target_link_libraries(echat_core PUBLIC
    Qt6::Core Qt6::Network Qt6::Bluetooth Qt6::Sql ${ECHAT_SODIUM_TARGET}
)
target_compile_definitions(echat_core PUBLIC ECHAT_HAVE_MSQUIC=${ECHAT_HAVE_MSQUIC})
if (ECHAT_HAVE_MSQUIC)
    target_link_libraries(echat_core PUBLIC ${ECHAT_MSQUIC_TARGET})
endif()

qt_add_executable(EChat
    src/main.cpp
    src/app/Appearance.h
    src/app/Appearance.cpp
    src/app/Localization.h
    src/app/Localization.cpp
    src/app/ExtensionMenu.h
    src/app/ExtensionMenu.cpp
    src/app/CounterPermissions.h
    src/app/PluginRuntime.h
    src/app/PluginRegistry.h
    src/app/PluginRegistry.cpp
    src/ui/ChatHistoryView.h
    src/ui/ComposerSend.h
    src/ui/DeviceDiscovery.h
    src/ui/DeviceDiscovery.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
    src/ui/FullMainWindow.h
    src/ui/FullMainWindow.cpp
)
target_link_libraries(EChat PRIVATE echat_core Qt6::Widgets)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(EChat PRIVATE Qt6::DBus)
endif()
set_target_properties(EChat PROPERTIES WIN32_EXECUTABLE TRUE)

file(GLOB ECHAT_TS_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/translations/echat_*.ts")
qt_add_translations(
    TARGETS EChat
    SOURCE_TARGETS EChat echat_core
    TS_FILES ${ECHAT_TS_FILES}
    RESOURCE_PREFIX /i18n
)
cmake_path(ABSOLUTE_PATH QT6_INSTALL_TRANSLATIONS
    BASE_DIRECTORY "${QT6_INSTALL_PREFIX}"
    OUTPUT_VARIABLE echat_qt_translations
)
set(echat_qt_catalogs "")
foreach(locale zh_CN it es)
    if(EXISTS "${echat_qt_translations}/qtbase_${locale}.qm")
        list(APPEND echat_qt_catalogs "${echat_qt_translations}/qtbase_${locale}.qm")
    endif()
endforeach()
if(echat_qt_catalogs)
    qt_add_resources(EChat echat_qt_translations
        PREFIX /i18n BASE "${echat_qt_translations}" FILES ${echat_qt_catalogs})
endif()


qt_add_executable(EChatCLI
    src/cli/main_cli.cpp
    src/cli/CliController.h
    src/cli/CliController.cpp
)
target_link_libraries(EChatCLI PRIVATE echat_core)
set_target_properties(EChatCLI PROPERTIES OUTPUT_NAME "echat-cli")

if (MSVC)
    target_compile_options(echat_core PRIVATE /W4)
else()
    target_compile_options(echat_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if (WIN32 AND MINGW)
    message(FATAL_ERROR "EChat Bluetooth on Windows requires a Qt MSVC build; MinGW is not supported by the Qt Bluetooth Windows backend used here.")
endif()

option(ECHAT_BUILD_TESTS "Build EChat self-tests" OFF)
if (ECHAT_BUILD_TESTS)
    enable_testing()
    qt_add_executable(EChatGuiDeliverySelfTest
        tests/GuiDeliverySelfTest.cpp
        src/app/Appearance.cpp
        src/ui/MainWindow.cpp src/ui/MainWindow.h
        src/ui/FullMainWindow.cpp src/ui/FullMainWindow.h
        src/ui/DeviceDiscovery.cpp src/ui/ChatHistoryView.h)
    target_link_libraries(EChatGuiDeliverySelfTest PRIVATE echat_core Qt6::Widgets)
    add_test(NAME GuiDelivery COMMAND EChatGuiDeliverySelfTest)
    set_tests_properties(GuiDelivery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 360)
    qt_add_executable(EChatReadReceiptSelfTest tests/ReadReceiptSelfTest.cpp)
    target_link_libraries(EChatReadReceiptSelfTest PRIVATE echat_core)
    add_test(NAME ReadReceipt COMMAND EChatReadReceiptSelfTest)
    set_tests_properties(ReadReceipt PROPERTIES TIMEOUT 120)
    qt_add_executable(EChatBurstDeliverySelfTest tests/BurstDeliverySelfTest.cpp)
    target_link_libraries(EChatBurstDeliverySelfTest PRIVATE echat_core)
    add_test(NAME BurstDelivery COMMAND EChatBurstDeliverySelfTest)
    set_tests_properties(BurstDelivery PROPERTIES TIMEOUT 360)
    qt_add_executable(EChatComposerSendSelfTest tests/ComposerSendSelfTest.cpp)
    target_include_directories(EChatComposerSendSelfTest PRIVATE src)
    target_link_libraries(EChatComposerSendSelfTest PRIVATE Qt6::Widgets)
    add_test(NAME ComposerSend COMMAND EChatComposerSendSelfTest)
    set_tests_properties(ComposerSend PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(EChatRelayWireSelfTest tests/RelayWireSelfTest.cpp)
    target_include_directories(EChatRelayWireSelfTest PRIVATE src)
    set_target_properties(EChatRelayWireSelfTest PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    add_test(NAME RelayWire COMMAND EChatRelayWireSelfTest)
    qt_add_executable(EChatTransportManagerSelfTest tests/TransportManagerSelfTest.cpp)
    target_link_libraries(EChatTransportManagerSelfTest PRIVATE echat_core)
    add_test(NAME TransportManager COMMAND EChatTransportManagerSelfTest)
    add_executable(EChatPluginRuntimeSelfTest tests/PluginRuntimeSelfTest.cpp)
    target_include_directories(EChatPluginRuntimeSelfTest PRIVATE src)
    set_target_properties(EChatPluginRuntimeSelfTest PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
    add_test(NAME PluginRuntime COMMAND EChatPluginRuntimeSelfTest)
    qt_add_executable(EChatPluginSelfTest tests/PluginSelfTest.cpp src/app/PluginRegistry.cpp)
    target_include_directories(EChatPluginSelfTest PRIVATE src)
    target_link_libraries(EChatPluginSelfTest PRIVATE Qt6::Core)
    add_test(NAME PluginRegistry COMMAND EChatPluginSelfTest)
    qt_add_executable(EChatCryptoSelfTest tests/CryptoSelfTest.cpp)
    target_link_libraries(EChatCryptoSelfTest PRIVATE echat_core)
    add_test(NAME Crypto COMMAND EChatCryptoSelfTest)

    qt_add_executable(EChatReliabilitySelfTest tests/ReliabilitySelfTest.cpp)
    target_link_libraries(EChatReliabilitySelfTest PRIVATE echat_core)
    add_test(NAME Reliability COMMAND EChatReliabilitySelfTest)
endif()
