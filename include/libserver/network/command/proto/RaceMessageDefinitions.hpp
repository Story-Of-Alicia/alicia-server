/**
 * Alicia Server - dedicated server software
 * Copyright (C) 2024 Story Of Alicia
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 **/

#ifndef RACE_MESSAGE_DEFINES_HPP
#define RACE_MESSAGE_DEFINES_HPP

#include "CommonStructureDefinitions.hpp"

#include "relay/RelayMessageDefinitions.hpp"

#include "libserver/network/command/CommandProtocol.hpp"
#include "libserver/data/DataDefinitions.hpp"
#include "libserver/util/Util.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace server::protocol
{

enum class RoomOptionType : uint16_t
{
  None = 0,
  Name = 1 << 0,
  PlayerCount = 1 << 1,
  Password = 1 << 2,
  GameMode = 1 << 3,
  MapBlockId = 1 << 4,
  NpcDifficulty = 1 << 5,
};

struct Avatar
{
  // List length specified with a uint8_t
  std::vector<Item> equipment{};
  Character character{};
  Horse mount{};
  uint32_t unk0{};
};

//! Racer
struct Racer
{
  bool isMaster{};
  uint8_t member2{};
  uint32_t level{};
  uint32_t oid{};
  uint32_t uid{};
  std::string name{};
  bool isReady{};
  TeamColor teamColor{TeamColor::None};
  bool isHidden{};
  bool isNPC{};

  std::optional<Avatar> avatar{};
  std::optional<uint32_t> npcTid{};

  struct
  {
    uint8_t unk0{};
    Rent rent{};
  } unk8{};

  Pet pet{};
  Guild guild{};
  League unk9{};
  enum class Role : uint8_t
  {
    User = 0,
    Op = 1,
    GameMaster = 2
  } role{Role::User};
  uint8_t unk11{0};
  uint8_t unk12{};
  Gender gender{Gender::Unspecified};
};

struct RoomDescription
{
  std::string name{};
  uint8_t maxPlayerCount{};
  std::string password{};
  // disables/enables adv map selection
  uint8_t gameModeMaps{};
  GameMode gameMode{};
  //! From the table `MapBlockInfo`.
  uint16_t mapBlockId{};
  // 0 waiting room, 1 race started?
  TeamMode teamMode{};
  uint16_t missionId{};
  uint8_t unk6{};
  // 0: 3lv, 1: 12lv, 2 and beyond: nothing?
  uint8_t skillBracket{};
};

struct AcCmdCREnterRoom
{
  uint32_t characterUid{};
  uint32_t oneTimePassword{};
  uint32_t roomUid{};

  static Command GetCommand()
  {
    return Command::AcCmdCREnterRoom;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(const AcCmdCREnterRoom& command, SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(AcCmdCREnterRoom& command, SourceStream& stream);
};

struct AcCmdCREnterRoomOK
{
  // List size specified with a uint32_t. Max size 10
  std::vector<Racer> racers{};

  bool isRoomWaiting{};
  uint32_t uid{};
  RoomDescription roomDescription{};

  //! The racer that is on a win streak.
  struct FfaWinStreakInfo
  {
    //! The UID of the character on a win streak.
    //! Only applicable for FFA/Solo races.
    data::Uid characterUid{};
    //! The amount consecutive wins of the character on a win streak.
    uint16_t winStreakCount{};
  } ffaWinStreak{};

  uint32_t unk4{};
  uint32_t unk5{};
  //! The elapsed time of the race, in seconds.
  //! This is visually presented in minutes.
  uint32_t elapsedTime{};

  //! Team that is on a win streak.
  //! Only deserialised/applied when `protocol::TeamMode::Team`.
  struct TeamWinStreakInfo
  {
    //! The team colour that is on a winning streak.
    protocol::TeamColor teamColor{};
    //! The win streak team's consecutive win counter.
    uint16_t winStreakCount{};
    //! The list of racers on the team with win streak.
    std::vector<data::Uid> characterUids{};
  } teamWinStreak{};

  uint32_t unk10{};
  float unk11{};
  uint32_t unk12{};
  uint32_t scrambleValue{};

  static Command GetCommand()
  {
    return Command::AcCmdCREnterRoomOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(const AcCmdCREnterRoomOK& command, SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(AcCmdCREnterRoomOK& command, SourceStream& stream);
};

struct AcCmdCREnterRoomCancel
{
  static Command GetCommand()
  {
    return Command::AcCmdCREnterRoomCancel;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(const AcCmdCREnterRoomCancel& command, SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(AcCmdCREnterRoomCancel& command, SourceStream& stream);
};

struct AcCmdCREnterRoomNotify
{
  Racer racer{};
  uint32_t averageTimeRecord{};

  static Command GetCommand()
  {
    return Command::AcCmdCREnterRoomNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(const AcCmdCREnterRoomNotify& command, SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(AcCmdCREnterRoomNotify& command, SourceStream& stream);
};

struct AcCmdCRChangeRoomOptions
{
  RoomOptionType optionsBitfield{};
  std::string name{};
  uint8_t playerCount{};
  std::string password{};
  GameMode gameMode{};
  uint16_t mapBlockId{};
  uint8_t npcDifficulty{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeRoomOptions;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeRoomOptions& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeRoomOptions& command,
    SourceStream& stream);
};

struct AcCmdCRChangeRoomOptionsNotify
{
  RoomOptionType optionsBitfield{};
  std::string name{};
  uint8_t playerCount{};
  std::string password{}; // password
  GameMode gameMode{};
  uint16_t mapBlockId{};
  uint8_t npcDifficulty{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeRoomOptionsNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeRoomOptionsNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeRoomOptionsNotify& command,
    SourceStream& stream);
};

struct AcCmdCRChangeTeam
{
  uint32_t characterOid{};
  TeamColor teamColor{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeTeam;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeTeam& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeTeam& command,
    SourceStream& stream);
};

struct AcCmdCRChangeTeamOK
{
  uint32_t characterOid{};
  TeamColor teamColor{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeTeamOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeTeamOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeTeamOK& command,
    SourceStream& stream);
};

struct AcCmdCRChangeTeamNotify
{
  uint32_t characterOid{};
  TeamColor teamColor{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeTeamNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeTeamNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeTeamNotify& command,
    SourceStream& stream);
};

struct AcCmdCRLeaveRoom
{
  static Command GetCommand()
  {
    return Command::AcCmdCRLeaveRoom;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRLeaveRoom& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRLeaveRoom& command,
    SourceStream& stream);
};

struct AcCmdCRLeaveRoomOK
{
  static Command GetCommand()
  {
    return Command::AcCmdCRLeaveRoomOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRLeaveRoomOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRLeaveRoomOK& command,
    SourceStream& stream);
};

struct AcCmdCRLeaveRoomNotify
{
  uint32_t characterId{};
  uint32_t unk0{};
  static Command GetCommand()
  {
    return Command::AcCmdCRLeaveRoomNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRLeaveRoomNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRLeaveRoomNotify& command,
    SourceStream& stream);
};

struct AcCmdCRStartRace
{
  // List size specified with a byte. Max size 10 (potentially)
  std::vector<uint16_t> unk0{};

  static Command GetCommand()
  {
    return Command::AcCmdCRStartRace;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStartRace& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStartRace& command,
    SourceStream& stream);
};

struct AcCmdCRStartRaceNotify
{
  GameMode raceGameMode{};
  TeamMode raceTeamMode{};
  // this is an oid of a special player
  uint16_t hostOid{};
  uint32_t member4{}; // Room ID?
  uint16_t raceMapBlockId{};

  // List size specified with a uint8_t. Max size 10
  struct Player
  {
    uint16_t oid{};
    std::string name{};
    uint8_t unk2{};
    uint8_t unk3{};
    uint16_t p2dId{};
    TeamColor teamColor{};
    //! The OID of the peer responsible for simulating
    //! this AI racer (0 for human racers).
    uint16_t controllerOid{};
    //! The ID of the AI rider (AIRiderInfo table) for AI racers,
    //! 0 for human racers. The client resolves the rider's
    //! behavior and equipment from it.
    uint32_t aiRiderId{};
  };
  std::vector<Player> racers{};

  uint32_t p2pRelayAddress{};
  uint16_t p2pRelayPort{};

  uint8_t unk6{};

  struct RaceRecord
  {
    // The ID of the map.
    uint16_t mapBlockId{};
    //! Game mode of the race.
    GameMode gameMode{};
    //! Team mode of the race.
    TeamMode teamMode{};
    //! Final record time, in milliseconds.
    uint32_t finalRecordMs{};

    //! Sector times in a lap, in milliseconds.
    struct LapRecord
    {
      //! Time for sector 1, in milliseconds.
      //! Also known as the early section.
      uint32_t sector1Ms{};
      //! Time for sector 2, in milliseconds.
      //! Also known as the middle section.
      uint32_t sector2Ms{};
      //! Time for sector 3, in milliseconds.
      //! Also known as the late section.
      uint32_t sector3Ms{};
    };

    //! Lap sector times in milliseconds, per lap, for this race.
    //! Start race notify - indicates the lap sector times to beat.
    //! Race result notify - unknown.
    //! Max (underlying protocol) count is 32 (0x20) values.
    //! Max lap count is 10 laps.
    std::vector<LapRecord> lapRecords{};

    //! Team mode Single only.
    struct TrainingRecord
    {
      uint16_t totalNumberOfSpurs{};
      uint16_t maximumContinuousSpurs{};
      uint16_t numberOfPerfectSpurs{};
      uint16_t perfectJumpMaximumCombo{};
      uint16_t numberOfJumpObstacleCollisions{};
      //! The difficulty that was cleared for training.
      uint8_t clearedDifficulty{};
    } trainingRecord{};

    uint32_t member13{};

    static void Write(
      const RaceRecord& command,
      SinkStream& stream);

    static void Read(
      RaceRecord& command,
      SourceStream& stream);
  } raceRecord{};

  struct Struct2
  {
    uint32_t unk0{};
    uint32_t unk1{};
    uint32_t unk2{};
    uint32_t unk3{};

    static void Write(
      const Struct2& command,
      SinkStream& stream);

    static void Read(
      Struct2& command,
      SourceStream& stream);
  } unk10{};

  uint16_t raceMissionId{};
  uint8_t unk12{};

  struct ActiveSkillSet
  {
    //! Skill set ID
    uint8_t setId{};
    //! Unused TODO: confirm this
    uint32_t unk1{};
    //! Skills (including bonus). Max 3 skills
    std::array<uint32_t, 3> skills{};

    static void Write(
      const ActiveSkillSet& command,
      SinkStream& stream);

    static void Read(
      ActiveSkillSet& command,
      SourceStream& stream);
  } racerActiveSkillSet{};

  //! Sets if horses can be injured in this race.
  bool isHorseInjuryEnabled{false};
  //! Carnival (FestivalMissionInfo)
  uint32_t carnivalType{};
  //! Weather (MapWeatherInfo)
  //! Snow has snow, rain only has cloudy weather
  uint32_t weatherType{};
  uint8_t unk17{};

  // List size specified with a byte. Max size 8
  struct Unk18Element
  {
    uint16_t unk0{};
    // List size specified with a byte. Max size 3
    std::vector<uint32_t> unk1{};
  };
  std::vector<Unk18Element> unk18{};

  static Command GetCommand()
  {
    return Command::AcCmdCRStartRaceNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStartRaceNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStartRaceNotify& command,
    SourceStream& stream);
};

struct AcCmdCRStartRaceCancel
{
  enum class Reason : uint8_t
  {
    Generic = 0,
    NotReady = 1,
    NotTeamBalance = 2,
    TeamLimit = 3,
    ServiceClosed = 4,
    FfaNotEnoughPlayers = 5,
    NotEnoughCarrotsForFee = 6,
  } reason{};

  static Command GetCommand()
  {
    return Command::AcCmdCRStartRaceCancel;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStartRaceCancel& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStartRaceCancel& command,
    SourceStream& stream);
};

struct AcCmdUserRaceTimer
{
  //! A count of 100ns intervals since the system start.
  uint64_t clientClock{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceTimer;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceTimer& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceTimer& command,
    SourceStream& stream);
};

struct AcCmdUserRaceTimerOK
{
  //! A count of 100ns intervals since the system start.
  uint64_t clientRaceClock{};
  //! A count of 100ns intervals since the system start.
  uint64_t serverRaceClock{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceTimerOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceTimerOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceTimerOK& command,
    SourceStream& stream);
};

struct AcCmdCRLoadingComplete
{
  static Command GetCommand()
  {
    return Command::AcCmdCRLoadingComplete;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRLoadingComplete& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRLoadingComplete& command,
    SourceStream& stream);
};

struct AcCmdCRLoadingCompleteNotify
{
  uint16_t oid{};

  static Command GetCommand()
  {
    return Command::AcCmdCRLoadingCompleteNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRLoadingCompleteNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRLoadingCompleteNotify& command,
    SourceStream& stream);
};

struct AcCmdCRChat
{
  std::string message;
  uint8_t unknown{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChat;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChat& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChat& command,
    SourceStream& stream);
};

struct AcCmdCRChatNotify
{
  std::string message;
  std::string author;
  bool isSystem{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChatNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChatNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChatNotify& command,
    SourceStream& stream);
};

struct AcCmdCRReadyRace
{
  static Command GetCommand()
  {
    return Command::AcCmdCRReadyRace;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRReadyRace& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRReadyRace& command,
    SourceStream& stream);
};

struct AcCmdCRReadyRaceNotify
{
  uint32_t characterUid{};
  bool isReady{};

  static Command GetCommand()
  {
    return Command::AcCmdCRReadyRaceNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRReadyRaceNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRReadyRaceNotify& command,
    SourceStream& stream);
};

struct AcCmdUserRaceCountdown
{
  uint64_t raceStartTimestamp{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceCountdown;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceCountdown& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceCountdown& command,
    SourceStream& stream);
};

struct AcCmdUserRaceFinal
{
  //! Racer character OID.
  int16_t oid{};
  //! Race course time in milliseconds.
  std::chrono::milliseconds courseTime{};
  //! Race track progress. Scales with lap count.
  //! `-1` indicates all laps completed.
  float raceTrackProgress{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceFinal;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceFinal& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceFinal& command,
    SourceStream& stream);
};

struct AcCmdUserRaceFinalNotify
{
  //! Racer character OID.
  uint16_t oid{};
  //! Race course time in milliseconds.
  //! Anything negative indicates DNF/Time Over.
  uint32_t courseTime{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceFinal;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceFinalNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceFinalNotify& command,
    SourceStream& stream);
};

struct AcCmdCRRaceResult
{
  uint8_t member1{};
  uint32_t gainedClassProgress{};
  uint32_t member3{};
  uint32_t member4{};
  uint32_t member5{};
  uint32_t member6{};
  uint32_t member7{};
  uint32_t member8{};
  uint32_t member9{};
  //! Recorded lap sector times in milliseconds, per lap, for this race.
  //! Each lap contains 3 sectors.
  //! Max (underlying protocol) count is 32 (0x20) values.
  //! Max lap count is 10 laps.
  std::vector<protocol::AcCmdCRStartRaceNotify::RaceRecord::LapRecord> lapRecords{};
  uint8_t member11{};
  uint32_t member12{};
  uint16_t member13{};
  uint8_t member14{};

  static Command GetCommand()
  {
    return Command::AcCmdCRRaceResult;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRaceResult& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRaceResult& command,
    SourceStream& stream);
};

struct AcCmdCRRaceResultOK
{
  //! A flag indicating whether the client should save a replay of the race.
  bool recordReplay{};
  //! A unique key of the result.
  //! Used to identify the replay.
  uint64_t resultKey{};
  //! Post-race horse fatigue.
  //! Fatigue max = 1500
  uint16_t horseFatigue{};
  //! TODO: Appears to be unused.
  uint16_t member4{};
  //! A flag indicating that player's mount has achieved all
  //! the proficiency requirements and unlocked mount's emblem.
  bool notifyEmblemUnlocked{false};
  //! The current carrot balance of the character, with the difference (carrots earned) calculated by the client.
  uint32_t currentCarrots{};

  static Command GetCommand()
  {
    return Command::AcCmdCRRaceResultOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRaceResultOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRaceResultOK& command,
    SourceStream& stream);
};

struct AcCmdRCRaceResultNotify
{
  struct ScoreInfo
  {
    uint32_t uid{};
    std::string name{};
    //! Time in milliseconds.
    uint32_t courseTime{};
    //! Room Average Time Record in milliseconds
    uint32_t member4{};
    uint32_t experience{};
    uint32_t member6{};
    uint32_t carrots{};
    uint32_t level{};
    // this is copied as memcpy
    TeamColor teamColor{};
    uint32_t member10{};
    uint16_t member11{};
    uint16_t member12{};
    //! Time in milliseconds.
    uint32_t recordTimeDifference{};
    uint32_t levelProgress{};
    uint32_t horseClassProgress{};
    AcCmdCRStartRaceNotify::Struct2 achievements{};
    enum Bitset : uint32_t
    {
      LevelUp = 1 << 1,
      NewRecord = 1 << 2,
      Connected = 1 << 6,
      LevelUpBonusCarrots = 1 << 7,
      RankingBonusCarrotsAndExperience = 1 << 8,
      ItemBonusExperience = 1 << 9,
      PcBangBonusCarrotsAndExperience = 1 << 10,
      EventBonusCarrots = 1 << 11,
      EventBonusExperience = 1 << 12,
    } bitset;
    std::string mountName{};
    uint16_t growthPoints{};
    uint8_t horseClass{};
    uint32_t bonusCarrots{};
    // ! Revenge something
    uint32_t member22{};
    AcCmdCRStartRaceNotify::RaceRecord raceRecord{};
    //! The reward given to the racer upon successfully beating the speed/magic training.
    //! Relates to `AcCmdCRStartRaceNotify::Struct1::clearedDifficulty`
    uint32_t trainingCarrotReward{};
    uint8_t member25{};
    //! Stamina reduction ratio percentage. Default is 100 (100% consumption).
    uint32_t staminaDecRatio{100};
    uint32_t member27{};
  };

  //! Max 16 entries, short as size
  std::vector<ScoreInfo> scores{};
  AcCmdCRStartRaceNotify::ActiveSkillSet racerActiveSkillSet{};

  uint32_t member3{};
  uint32_t member4{};

  static Command GetCommand()
  {
    return Command::AcCmdRCRaceResultNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCRaceResultNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCRaceResultNotify& command,
    SourceStream& stream);
};

struct AcCmdCRP2PResult
{
  uint16_t oid{};
  uint32_t member2{};
  std::array<std::string, 3> podium{};

  static Command GetCommand()
  {
    return Command::AcCmdCRP2PResult;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRP2PResult& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRP2PResult& command,
    SourceStream& stream);
};

struct AcCmdUserRaceP2PResult
{
  struct Something
  {
    uint16_t oid{};
    uint8_t member2{};
  };

  //! Max 16 entries.
  std::vector<Something> member1;

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceP2PResult;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceP2PResult& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceP2PResult& command,
    SourceStream& stream);
};

struct AcCmdGameRaceP2PResult
{
  struct Something
  {
    uint16_t oid{};
    uint8_t member2{};
  };

  //! Max 16 entries.
  std::vector<Something> member1;

  static Command GetCommand()
  {
    return Command::AcCmdGameRaceP2PResult;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdGameRaceP2PResult& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdGameRaceP2PResult& command,
    SourceStream& stream);
};

struct AcCmdCRAwardStart
{
  uint32_t member1;

  static Command GetCommand()
  {
    return Command::AcCmdCRAwardStart;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRAwardStart& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRAwardStart& command,
    SourceStream& stream);
};

struct AcCmdCRAwardEnd
{
  static Command GetCommand()
  {
    return Command::AcCmdCRAwardEnd;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRAwardEnd& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRAwardEnd& command,
    SourceStream& stream);
};

struct AcCmdRCAwardNotify
{
  uint32_t member1;

  static Command GetCommand()
  {
    return Command::AcCmdRCAwardNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCAwardNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCAwardNotify& command,
    SourceStream& stream);
};

struct AcCmdCRAwardEndNotify
{
  uint16_t unk0{};

  static Command GetCommand()
  {
    return Command::AcCmdCRAwardEndNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRAwardEndNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRAwardEndNotify& command,
    SourceStream& stream);
};

struct AcCmdCRStarPointGet
{
  //! Oid of the calling character
  uint16_t characterOid; // oid?
  uint32_t unk1;
  uint32_t gainedStarPoints;

  static Command GetCommand()
  {
    return Command::AcCmdCRStarPointGet;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStarPointGet& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStarPointGet& command,
    SourceStream& stream);
};

struct AcCmdCRStarPointGetOK
{
  //! Oid of the affected character
  uint16_t characterOid;
  //! Speed/magic boost value
  uint32_t starPointValue;
  //! Only works on magic gamemode, will give magic item regardless of magic gauge
  bool giveMagicItem;

  static Command GetCommand()
  {
    return Command::AcCmdCRStarPointGetOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStarPointGetOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStarPointGetOK& command,
    SourceStream& stream);
};

struct AcCmdCRRequestSpur
{
  uint16_t characterOid;
  uint8_t activeBoosters;
  uint8_t comboBreak; // combo break?

  static Command GetCommand()
  {
    return Command::AcCmdCRRequestSpur;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRequestSpur& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRequestSpur& command,
    SourceStream& stream);
};

struct AcCmdCRRequestSpurOK
{
  uint16_t characterOid;
  uint8_t activeBoosters;
  uint32_t startPointValue; // current star point? (gauge)
  uint8_t comboBreak;

  static Command GetCommand()
  {
    return Command::AcCmdCRRequestSpurOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRequestSpurOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRequestSpurOK& command,
    SourceStream& stream);
};

struct AcCmdCRHurdleClearResult
{
  uint16_t characterOid;
  enum class HurdleClearType : uint8_t
  {
    Perfect = 0,
    Good = 1,
    DoubleJumpOrGlide = 2,
    Collision = 3
  };
  HurdleClearType hurdleClearType;

  static Command GetCommand()
  {
    return Command::AcCmdCRHurdleClearResult;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRHurdleClearResult& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRHurdleClearResult& command,
    SourceStream& stream);
};

struct AcCmdCRHurdleClearResultOK
{
  uint16_t characterOid;
  AcCmdCRHurdleClearResult::HurdleClearType hurdleClearType;
  //! Max combo is 99
  uint32_t jumpCombo;
  uint32_t unk3;

  static Command GetCommand()
  {
    return Command::AcCmdCRHurdleClearResultOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRHurdleClearResultOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRHurdleClearResultOK& command,
    SourceStream& stream);
};

struct AcCmdCRStartingRate
{
  uint16_t characterOid;
  uint32_t unk1; // Forward velocity??
  uint32_t boostGained;

  static Command GetCommand()
  {
    return Command::AcCmdCRStartingRate;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStartingRate& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStartingRate& command,
    SourceStream& stream);
};

struct AcCmdCRRequestMagicItem
{
  uint16_t characterOid; // character oid?
  uint32_t member2; // item type? 0 = request random?

  static Command GetCommand()
  {
    return Command::AcCmdCRRequestMagicItem;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRequestMagicItem& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRequestMagicItem& command,
    SourceStream& stream);
};

struct AcCmdCRRequestMagicItemOK
{
  uint16_t characterOid; // character oid?
  uint32_t magicItemId; // item type?
  uint32_t member3; // star point reset?

  static Command GetCommand()
  {
    return Command::AcCmdCRRequestMagicItemOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRequestMagicItemOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRequestMagicItemOK& command,
    SourceStream& stream);
};

struct AcCmdCRRequestMagicItemNotify
{
  uint32_t magicItemId; // item id?
  uint16_t characterOid; // character oid?

  static Command GetCommand()
  {
    return Command::AcCmdCRRequestMagicItemNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRequestMagicItemNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRequestMagicItemNotify& command,
    SourceStream& stream);
};

struct AcCmdUserRaceUpdatePos
{
  //! Character oid
  uint16_t oid{};
  //! Position
  protocol::Vector3 position{};
  //! Rotation
  std::array<float, 3> member3{};
  //! Speed
  float member4{};
  //! 1 = In the air
  uint16_t member5{};
  //! Race track progress
  float progress{};
  //! Ticks since connected to race director?
  uint32_t member7{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceUpdatePos;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceUpdatePos& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceUpdatePos& command,
    SourceStream& stream);
};

struct AcCmdRCRoomCountdown
{
  //! In milliseconds.
  uint32_t countdown{};
  uint16_t mapBlockId{};
  protocol::BonusCourseType bonusCourseType{};

  static Command GetCommand()
  {
    return Command::AcCmdRCRoomCountdown;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCRoomCountdown& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCRoomCountdown& command,
    SourceStream& stream);
};

struct AcCmdRCRoomCountdownCancel
{
  static Command GetCommand()
  {
    return Command::AcCmdRCRoomCountdownCancel;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCRoomCountdownCancel& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCRoomCountdownCancel& command,
    SourceStream& stream);
};

struct AcCmdCRChangeMasterNotify
{
  //! A character UID of the new master.
  uint32_t masterUid;

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeMasterNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeMasterNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeMasterNotify& command,
    SourceStream& stream);
};

struct AcCmdCRRelayCommand
{
  uint8_t member1{};
  uint16_t member2{};

  static Command GetCommand()
  {
    return Command::AcCmdCRRelayCommand;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRelayCommand& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRelayCommand& command,
    SourceStream& stream);
};

struct AcCmdCRRelayCommandNotify
{
  uint8_t member1{};
  uint16_t member2{};

  static Command GetCommand()
  {
    return Command::AcCmdCRRelayCommandNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRelayCommandNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRelayCommandNotify& command,
    SourceStream& stream);
};

struct AcCmdCRRelay
{
  // Begin protocol data

  //! Relay packet origin racer oid.
  uint16_t fromOid;
  //! Relay packet destination racer oid.
  //! Can be 0, which indicates broadcast.
  uint16_t toOid;
  protocol::relay::RelayCommandId payloadType{};
  std::vector<uint8_t> data;

  // End protocol data

  protocol::relay::Snapshot snapshot{};
  protocol::relay::SyncProgress syncProgress{};
  protocol::relay::SlidingMotion slidingMotion{};
  protocol::relay::SpurLevel spurLevel{};
  protocol::relay::SyncGoalIn syncGoalIn{};
  protocol::relay::NetSetLayerAnimation netSetLayerAnimation{};
  protocol::relay::BroadcastCharacterUid broadcastCharacterUid{};
  protocol::relay::ResetPosOther resetPosOther{};
  protocol::relay::SetTargetState setTargetState{};
  protocol::relay::NetSetState netSetState{};

  static Command GetCommand()
  {
    return Command::AcCmdCRRelay;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRelay& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRelay& command,
    SourceStream& stream);
};

struct AcCmdCRRelayNotify
{
  //! Relay packet origin racer oid.
  uint16_t fromOid;
  //! Relay packet destination racer oid.
  //! Can be 0, which indicates broadcast.
  uint16_t toOid;
  protocol::relay::RelayCommandId payloadType;
  std::vector<uint8_t> data;

  static Command GetCommand()
  {
    return Command::AcCmdCRRelayNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRelayNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRelayNotify& command,
    SourceStream& stream);
};

struct AcCmdRCTeamSpurGauge
{
  TeamColor team{};
  // Team hooves go on fire at 25.0f (maybe higher)
  float currentPoints{};
  // New points
  float newPoints{};
  //! The speed at which the gauge or marker moves at. Can be negative to roll backwards.
  float markerSpeed{};
  //! This is deserialised and handled but not used in the `GameMsg` callback.
  uint16_t reserved1{};
  // 3 - resets gauge (set member2 + opposingTeamMarker to 0?)
  // Incident? Mentions of RcIncidentMgr when referenced
  uint32_t unk5{};

  static Command GetCommand()
  {
    return Command::AcCmdRCTeamSpurGauge;
  }
  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCTeamSpurGauge& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCTeamSpurGauge& command,
    SourceStream& stream);
};

struct AcCmdUserRaceActivateInteractiveEvent
{
  uint32_t member1{};
  uint16_t characterOid{};
  uint64_t member3{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceActivateInteractiveEvent;
  }
  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceActivateInteractiveEvent& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceActivateInteractiveEvent& command,
    SourceStream& stream);
};

struct AcCmdUserRaceActivateEvent
{
  uint32_t eventId{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceActivateEvent;
  }
  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceActivateEvent& command,
    SinkStream& stream);
    
  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceActivateEvent& command,
    SourceStream& stream);
};

struct AcCmdUserRaceActivateEventNotify
{
  uint32_t eventId{};
  uint16_t characterOid{};

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceActivateEvent;
  }
  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceActivateEventNotify& command,
    SinkStream& stream);
    
  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceActivateEventNotify& command,
    SourceStream& stream);
};

struct AcCmdUserRaceDeactivateEvent
{
  uint32_t eventId{};
  
  static Command GetCommand()
  {
    return Command::AcCmdUserRaceDeactivateEvent;
  }
  //! Writes the command to a provided sink buffer.
  //! @param command Command.
  //! @param buffer Sink buffer.
  static void Write(
    const AcCmdUserRaceDeactivateEvent& command, SinkStream& buffer);

  //! Reader a command from a provided source buffer.
  //! @param command Command.
  //! @param buffer Source buffer.
  static void Read(
    AcCmdUserRaceDeactivateEvent& command, SourceStream& buffer);
};

struct AcCmdUserRaceDeactivateEventNotify
{
  uint32_t eventId{};
  uint16_t characterOid{};
  
  static Command GetCommand()
  {
    return Command::AcCmdUserRaceDeactivateEvent;
  }
  //! Writes the command to a provided sink buffer.
  //! @param command Command.
  //! @param buffer Sink buffer.
  static void Write(
    const AcCmdUserRaceDeactivateEventNotify& command, SinkStream& buffer);

  //! Reader a command from a provided source buffer.
  //! @param command Command.
  //! @param buffer Source buffer.
  static void Read(
    AcCmdUserRaceDeactivateEventNotify& command, SourceStream& buffer);
};

struct AcCmdCRUseMagicItem
{
  // vFunc_2
  uint16_t characterOid;
  //! Read and switch/case depends on it
  uint32_t magicItemId;

  // sub_45ed60
  struct IceWallProperties
  {
    std::array<float, 3> member1;
    std::array<float, 3> member2;
  };
  std::optional<IceWallProperties> iceWallProperties;

  // sub_4d5460
  // In the IceWall, normal spawns one icicle and critical spawns three.
  // This list containes values [2] for normal and [1, 2, 3] for critical.
  std::vector<uint16_t> targetList;

  // vFunc_4 @ 0x00698540
  uint32_t unk3;

  struct Optional3
  {
    float member1; // cast time?
    float member2; // total cast time?
  };
  std::optional<Optional3> optional3;

  static Command GetCommand()
  {
    return Command::AcCmdCRUseMagicItem;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseMagicItem& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseMagicItem& command,
    SourceStream& stream);
};

struct AcCmdCRUseMagicItemCancel
{
  static Command GetCommand()
  {
    return Command::AcCmdCRUseMagicItemCancel;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseMagicItemCancel& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseMagicItemCancel& command,
    SourceStream& stream);
};

struct AcCmdCRUseMagicItemOK
{
  uint16_t characterOid;
  uint32_t magicItemId;

  // sub_45ed60
  std::optional<AcCmdCRUseMagicItem::IceWallProperties> iceWallProperties;
  // sub_4d5460
  std::vector<uint16_t> targetList;

  uint16_t effectInstanceId;
  // TODO: is this correct type?
  float unk4;
  
  static Command GetCommand()
  {
    return Command::AcCmdCRUseMagicItemOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseMagicItemOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseMagicItemOK& command,
    SourceStream& stream);
};

struct AcCmdCRUseMagicItemNotify
{
  // Same struct as AcCmdCRUseMagicItem
  uint16_t characterOid;
  uint32_t magicItemId;

  // sub_45ed60
  std::optional<AcCmdCRUseMagicItem::IceWallProperties> iceWallProperties;
  // sub_4d5460
  std::vector<uint16_t> targetList;

  uint16_t effectInstanceId;
  float unk4;

  static Command GetCommand()
  {
    return Command::AcCmdCRUseMagicItemNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseMagicItemNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseMagicItemNotify& command,
    SourceStream& stream);
};

struct AcCmdCRUseItemSlotOK 
{
  uint32_t magicItemId;  
  uint16_t characterOid;

  static Command GetCommand()
  {
    return Command::AcCmdCRUseItemSlotOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseItemSlotOK& command,
    SinkStream& stream);

  //! Reads the command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseItemSlotOK& command,
    SourceStream& stream);
};

struct AcCmdCRUseItemSlotNotify 
{
  uint32_t magicItemId;
  // Suspected effectInstanceId (pattern matches with other UseItem command)   
  uint16_t unk1;
  uint16_t characterOid;

  static Command GetCommand()
  {
    return Command::AcCmdCRUseItemSlotNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRUseItemSlotNotify& command,
    SinkStream& stream);

  //! Reads the command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRUseItemSlotNotify& command,
    SourceStream& stream);
};

struct AcCmdGameRaceItemSpawn
{
  uint32_t itemId{};
  uint32_t itemType{};
  std::array<float, 3> position;
  std::array<float, 4> orientation;
  uint8_t sizeLevel{};
  //! Delay before removal in milliseconds.
  int32_t removeDelay{};

  static Command GetCommand()
  {
    return Command::AcCmdGameRaceItemSpawn;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdGameRaceItemSpawn& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdGameRaceItemSpawn& command,
    SourceStream& stream);
};

struct AcCmdUserRaceItemGet
{
  uint16_t characterOid;
  uint16_t itemDeckId;
  uint32_t unk3;

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceItemGet;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceItemGet& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceItemGet& command,
    SourceStream& stream);
};

struct AcCmdGameRaceItemGet
{
  uint16_t characterOid;
  uint32_t itemId;
  uint32_t itemType;

  static Command GetCommand()
  {
    return Command::AcCmdGameRaceItemGet;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdGameRaceItemGet& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdGameRaceItemGet& command,
    SourceStream& stream);
};

struct AcCmdGameQuestItemSpawn
{
  uint32_t itemId{};
  uint32_t questItemId{};
  uint32_t itemType{};
  std::array<float, 3> position;
  std::array<float, 4> orientation;
  uint8_t sizeLevel{};
  //! Delay before removal in milliseconds.
  uint32_t removeDelay{};

  static Command GetCommand()
  {
    return Command::AcCmdGameQuestItemSpawn;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdGameQuestItemSpawn& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdGameQuestItemSpawn& command,
    SourceStream& stream);
};

struct AcCmdGameQuestItemGet
{
  uint16_t characterOid{};
  uint32_t itemId{};
  uint32_t questItemId{};
  uint32_t itemType{};

  static Command GetCommand()
  {
    return Command::AcCmdGameQuestItemGet;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdGameQuestItemGet& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdGameQuestItemGet& command,
    SourceStream& stream);
};

// Magic Targeting Commands for Bolt System
struct AcCmdCRStartMagicTarget
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdCRStartMagicTarget;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRStartMagicTarget& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRStartMagicTarget& command,
    SourceStream& stream);
};

struct AcCmdCRChangeMagicTarget
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeMagicTarget;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeMagicTarget& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeMagicTarget& command,
    SourceStream& stream);
};

struct AcCmdCRChangeMagicTargetNotify
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeMagicTargetNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeMagicTargetNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeMagicTargetNotify& command,
    SourceStream& stream);
};

struct AcCmdCRChangeMagicTargetOK
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeMagicTargetOK;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeMagicTargetOK& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeMagicTargetOK& command,
    SourceStream& stream);
};

struct AcCmdCRChangeMagicTargetCancel
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeMagicTargetCancel;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeMagicTargetCancel& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeMagicTargetCancel& command,
    SourceStream& stream);
};

struct AcCmdRCRemoveMagicTarget
{
  uint16_t effectInstanceId;
  uint16_t casterOid;
  uint16_t targetOid;
  uint16_t targetOid2;

  static Command GetCommand()
  {
    return Command::AcCmdRCRemoveMagicTarget;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCRemoveMagicTarget& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCRemoveMagicTarget& command,
    SourceStream& stream);
};

struct AcCmdRCMagicExpire
{
  uint32_t magicType;
  uint16_t firstObstacleInstanceId;
  uint16_t obstacleInstanceCount;
  uint8_t breakdown;

  static Command GetCommand()
  {
    return Command::AcCmdRCMagicExpire;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCMagicExpire& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCMagicExpire& command,
    SourceStream& stream);
};

struct AcCmdRCTriggerActivate
{
  uint16_t characterOid;
  uint32_t triggerType;     // Type of trigger/animation to activate
  uint32_t triggerValue;    // Additional trigger parameter
  float duration;           // Duration of the effect

  static Command GetCommand()
  {
    return Command::AcCmdRCTriggerActivate;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCTriggerActivate& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCTriggerActivate& command,
    SourceStream& stream);
};

struct AcCmdCRActivateSkillEffect
{
  uint16_t targetOid;
  uint32_t effectId;           // What skill/effect to activate
  uint16_t attackerOid;
  uint16_t effectInstanceId;    // Unique ID for this effect instance
  float unk2;

  static Command GetCommand()
  {
    return Command::AcCmdCRActivateSkillEffect;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRActivateSkillEffect& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRActivateSkillEffect& command,
    SourceStream& stream);
};

struct AcCmdRCAddSkillEffect
{
  uint16_t characterOid;    // Requester character Oid
  uint32_t effectId;        // Effect/animation ID (knockdown, stun, etc.)
  uint16_t targetOid;
  uint16_t attackerOid;
  uint16_t unk2;
  uint32_t unk3;

  struct ShieldEffect
  {
    uint32_t unk0;
    uint32_t unk1;
  };
  std::optional<ShieldEffect> shieldEffect;

  std::optional<uint32_t> boostEffectMs; // Effect time in milliseconds

  static Command GetCommand()
  {
    return Command::AcCmdRCAddSkillEffect;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCAddSkillEffect& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCAddSkillEffect& command,
    SourceStream& stream);
};

struct AcCmdRCRemoveSkillEffect
{
  uint16_t characterOid;    // Target character
  uint32_t effectId;        // Effect/animation ID to remove
  uint16_t targetOid;
  uint8_t unk1;

  static Command GetCommand()
  {
    return Command::AcCmdRCRemoveSkillEffect;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCRemoveSkillEffect& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCRemoveSkillEffect& command,
    SourceStream& stream);
};

struct AcCmdCRChangeSkillCardPresetID
{
  uint8_t setId{};
  //! Command gives this as u32, we cast it from u32 to GameMode in Read
  //! Could very possibly means tabId which would loosely correlate to GameMode
  GameMode gamemode{};

  static Command GetCommand()
  {
    return Command::AcCmdCRChangeSkillCardPresetID;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRChangeSkillCardPresetID& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRChangeSkillCardPresetID& command,
    SourceStream& stream);
};

struct AcCmdRCCreateObstacle
{
  uint16_t unk0;
  uint16_t unk1; // unused
  uint16_t unk2;
  std::array<float, 3> position{};

  static Command GetCommand()
  {
    return Command::AcCmdRCCreateObstacle;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCCreateObstacle& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCCreateObstacle& command,
    SourceStream& stream);
};

struct AcCmdRCObstacleStatus
{
  uint8_t unk0; // unused
  uint32_t deactivate; // Deactivates the obstacle if its 1
  uint32_t unk2; // Obstacle UID?

  static Command GetCommand()
  {
    return Command::AcCmdRCObstacleStatus;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCObstacleStatus& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCObstacleStatus& command,
    SourceStream& stream);
};

//! Notifies game client that the racer, with that object ID, has disconnected from the race.
struct AcCmdUserRaceDeleteNotify
{
  //! OID of the racer.
  uint16_t racerOid;

  static Command GetCommand()
  {
    return Command::AcCmdUserRaceDeleteNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdUserRaceDeleteNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdUserRaceDeleteNotify& command,
    SourceStream& stream);
};

struct AcCmdCRKick
{
  uint32_t characterUid;

  static Command GetCommand()
  {
    return Command::AcCmdCRKick;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRKick& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRKick& command,
    SourceStream& stream);
};

struct AcCmdCRKickNotify
{
  uint32_t characterUid;

  static Command GetCommand()
  {
    return Command::AcCmdCRKickNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRKickNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRKickNotify& command,
    SourceStream& stream);
};

//! Server-initiated, clientbound race waiting room command.
//! "When {characterName} crosses the finish line, everyone gets a carrot bonus."
struct AcCmdRCTimeoutCareUser
{
  //! UID of the pitied character. 
  uint32_t characterUid{};

  static Command GetCommand()
  {
    return Command::AcCmdRCTimeoutCareUser;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCTimeoutCareUser& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCTimeoutCareUser& command,
    SourceStream& stream);
};

//! Server-initiated, clientbound command to notify that
//! an achievement has been updated/completed.
struct AcCmdRCAchievementUpdateNotify
{
  // Example configuration:
  // 10229/true/0/Bronze/555555
  // - This will complete 10229 Bronze tier and set carrots to 555555.

  // 10224/false/1/None/1111
  // - This will progress 10224 None tier by 1, and set carrots to 1111.

  //! The TID of the achievement.
  //! References libconfig/Achievements table.
  uint16_t achievementTid{};

  ObjectiveProgress objectiveProgress{};

  //! The final carrot count after the achievement.
  int32_t carrotBalance{};

  static Command GetCommand()
  {
    return Command::AcCmdRCAchievementUpdateNotify;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCAchievementUpdateNotify& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCAchievementUpdateNotify& command,
    SourceStream& stream);
};

struct AcCmdCRTriggerizeAct
{
  // Can either be 1 or 2. Why, I don't know.
  // But the handler checks for either one of these values.
  // Gamemode? Teammode?
  uint8_t unk0{};
  // Seems to be interactive object ID
  uint32_t unk1{};
  // Seems to be event ID
  uint16_t unk2{};

  static Command GetCommand()
  {
    return Command::AcCmdCRTriggerizeAct;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRTriggerizeAct& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRTriggerizeAct& command,
    SourceStream& stream);
};

struct AcCmdRCCreateItem
{
  uint32_t itemId{};
  uint32_t itemType{};
  protocol::Vector3 position{};
  uint32_t spawnStyle{};
  uint16_t spawnerId{};
  int32_t sizeLevel{};

  static Command GetCommand()
  {
    return Command::AcCmdRCCreateItem;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCCreateItem& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCCreateItem& command,
    SourceStream& stream);
};

struct AcCmdRCUpdateGameMoney
{
    uint32_t carrotBalance;
    uint32_t unk1;
    uint32_t unk2;

  static Command GetCommand()
  {
    return Command::AcCmdRCUpdateGameMoney;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCUpdateGameMoney& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCUpdateGameMoney& command,
    SourceStream& stream);
};

struct AcCmdRCGameCreateClientItem
{
  //! Invoker's character OID.
  uint16_t racerOid{};
  // Some kind of flag (valid values: 0, 1 only)
  // 0 - related to egg
  // 1 - possibly quest items?
  uint8_t unk1{};

  static Command GetCommand()
  {
    return Command::AcCmdRCGameCreateClientItem;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCGameCreateClientItem& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCGameCreateClientItem& command,
    SourceStream& stream);
};

struct AcCmdCRGameCreateClientItem
{
  uint16_t someonesOid{};
  // Same value as received in AcCmdRCGameCreateClientItem::unk1 by client
  uint8_t unk1{};
  protocol::Vector3 position{};
  // Rotation?
  std::array<float, 4> unk3{};

  static Command GetCommand()
  {
    return Command::AcCmdCRGameCreateClientItem;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRGameCreateClientItem& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRGameCreateClientItem& command,
    SourceStream& stream);
};

struct AcCmdRCObtainEgg
{
  uint32_t characterUid;
  uint32_t ItemUid;
  uint32_t ItemTid;

  static Command GetCommand()
  {
    return Command::AcCmdRCObtainEgg;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdRCObtainEgg& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdRCObtainEgg& command,
    SourceStream& stream);
};

struct AcCmdCRRestartRace
{
  // Empty

  static Command GetCommand()
  {
    return Command::AcCmdCRRestartRace;
  }

  //! Writes the command to a provided sink stream.
  //! @param command Command.
  //! @param stream Sink stream.
  static void Write(
    const AcCmdCRRestartRace& command,
    SinkStream& stream);

  //! Reader a command from a provided source stream.
  //! @param command Command.
  //! @param stream Source stream.
  static void Read(
    AcCmdCRRestartRace& command,
    SourceStream& stream);
};

} // namespace server::protocol

#endif // RACE_MESSAGE_DEFINES_HPP
