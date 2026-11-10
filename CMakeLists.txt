cmake_minimum_required(VERSION 3.20)

project(alicia-server)

option(BUILD_TESTS "Build tests" ON)

find_package(Boost 1.74.0 MODULE REQUIRED)

add_subdirectory(3rd-party SYSTEM)

include(cmake/Versioning.cmake)
get_semver()

# Version variables
set(AliciaServerBuildVersion ${ServerSemver})

# Generated version header.
configure_file(
        include/server/Version.hpp.in
        generated/Version.hpp)

# Project properties interface library
add_library(project-properties INTERFACE)
target_compile_features(project-properties
        INTERFACE cxx_std_23)

# Platform properties interface library
add_library(platform-properties INTERFACE)
if (${MSVC})
    target_compile_definitions(platform-properties INTERFACE
            _WIN32_WINNT=_WIN32_WINNT_WIN10
            NTDDI_VERSION=NTDDI_WIN10_19H1)
    target_link_libraries(platform-properties INTERFACE
            icu.lib)
elseif(MINGW)
    target_link_libraries(platform-properties INTERFACE
            icuuc icuio icuin ws2_32 mswsock)
else()
    target_link_libraries(platform-properties INTERFACE
            icuuc icui18n stdc++exp)
endif()

if (${MSVC})
    add_compile_options(/MP)
    target_compile_options(platform-properties INTERFACE
            /utf-8 /bigobj /W4 /permissive- /WX /wd4996 /wd4702)
else()
    target_compile_options(platform-properties INTERFACE
            -Wall -Wextra -Wpedantic -Wdeprecated-declarations)
endif()

# alicia-libserver target
add_library(alicia-libserver STATIC
        src/libserver/data/DataDirector.cpp
        src/libserver/data/DataRepair.cpp
        src/libserver/data/helper/ProtocolHelper.cpp
        src/libserver/data/file/FileDataSource.cpp
        src/libserver/data/pq/PqDataSource.cpp
        src/libserver/network/Server.cpp
        src/libserver/network/chatter/proto/ChatterMessageDefinitions.cpp
        src/libserver/network/chatter/ChatterProtocol.cpp
        src/libserver/network/chatter/ChatterServer.cpp
        src/libserver/network/command/CommandProtocol.cpp
        src/libserver/network/command/CommandServer.cpp
        src/libserver/network/command/proto/CommonMessageDefinitions.cpp
        src/libserver/network/command/proto/CommonStructureDefinitions.cpp
        src/libserver/network/command/proto/LobbyMessageDefinitions.cpp
        src/libserver/network/command/proto/RaceMessageDefinitions.cpp
        src/libserver/network/command/proto/RanchMessageDefinitions.cpp
        src/libserver/network/http/WebSocket.cpp
        src/libserver/registry/CharacterRegistry.cpp
        src/libserver/registry/CourseRegistry.cpp
        src/libserver/registry/BreedingRegistry.cpp
        src/libserver/registry/HorseRegistry.cpp
        src/libserver/registry/HousingRegistry.cpp
        src/libserver/registry/ItemRegistry.cpp
        src/libserver/registry/MagicRegistry.cpp
        src/libserver/registry/MissionRegistry.cpp
        src/libserver/registry/PetRegistry.cpp
        src/libserver/registry/QuestRegistry.cpp
        src/libserver/registry/SpeedRegistry.cpp
        src/libserver/registry/SystemContentRegistry.cpp
        src/libserver/registry/WeatherRegistry.cpp
        src/libserver/util/Locale.cpp
        src/libserver/util/Scheduler.cpp
        src/libserver/util/Stream.cpp
        src/libserver/util/Util.cpp
        src/libserver/util/Profiler.cpp)
target_include_directories(alicia-libserver PUBLIC
        include/)
target_link_libraries(alicia-libserver PRIVATE
        project-properties
        platform-properties)
target_link_libraries(alicia-libserver PUBLIC
        spdlog::spdlog
        Boost::headers
        nlohmann_json::nlohmann_json
        yaml-cpp::yaml-cpp
        zlibstatic
        tinyxml2
        libpqxx::pqxx)

# alicia-server target
add_executable(alicia-server
        src/server/authentication/AuthenticationService.cpp
        src/server/authentication/LocalAuthenticationBackend.cpp
        src/server/authentication/PostgresAuthenticationBackend.cpp
        src/server/main.cpp
        src/server/ServerInstance.cpp
        src/server/Config.cpp
        src/server/lobby/shop/Shop.cpp
        src/server/lobby/LobbyDirector.cpp
        src/server/lobby/LobbyNetworkHandler.cpp
        src/server/chat/AllChatDirector.cpp
        src/server/chat/PrivateChatDirector.cpp
        src/server/messenger/MessengerDirector.cpp
        src/server/race/MagicSystem.cpp
        src/server/race/RaceInstance.cpp
        src/server/race/RaceNetworkHandler.cpp
        src/server/ranch/BreedingMarket.cpp
        src/server/ranch/Genetics.cpp
        src/server/ranch/RanchDirector.cpp
        src/server/room/Room.cpp
        src/server/system/ChatSystem.cpp
        src/server/system/HorseSystem.cpp
        src/server/system/InfractionSystem.cpp
        src/server/system/ItemSystem.cpp
        src/server/system/ModerationSystem.cpp
        src/server/system/OtpSystem.cpp
        src/server/system/PotentialSystem.cpp
        src/server/system/QuestSystem.cpp
        src/server/system/RanchManagementSystem.cpp
        src/server/system/RoomSystem.cpp
        src/server/system/MatchmakingSystem.cpp
        src/server/system/RewardSystem.cpp
        src/server/telemetry/Telemetry.cpp
        src/server/tracker/RaceTracker.cpp
        src/server/tracker/RanchTracker.cpp
        src/server/race/RaceDirector.cpp)
target_include_directories(alicia-server
        PRIVATE include/)
target_link_libraries(alicia-server PRIVATE
        project-properties
        platform-properties
        alicia-libserver)
target_include_directories(alicia-server PUBLIC
        "${PROJECT_BINARY_DIR}/generated")

# alicia-migrate target
# Copies a file data source into a postgres data source.
add_executable(alicia-migrate
        src/tools/Migrate.cpp)
target_include_directories(alicia-migrate
        PRIVATE include/)
target_link_libraries(alicia-migrate PRIVATE
        project-properties
        platform-properties
        alicia-libserver)

if (BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif ()

if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(STATUS "Adding -fexperimental-library for Clang compiler")
    target_compile_options(alicia-libserver
            PRIVATE -fexperimental-library)
    target_compile_options(alicia-server
            PRIVATE -fexperimental-library)
    target_compile_options(alicia-migrate
            PRIVATE -fexperimental-library)
endif ()

add_custom_command(
        TARGET alicia-server POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/resources
        ${CMAKE_CURRENT_BINARY_DIR})
install(TARGETS alicia-server)
