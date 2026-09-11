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

#include "libserver/network/command/proto/RaceMessageDefinitions.hpp"
#include "libserver/network/chatter/ChatterServer.hpp"

#include "libserver/util/Stream.hpp"

#include <cassert>

namespace server::protocol
{

void WritePlayerRacer(SinkStream& stream, const Avatar& playerRacer)
{
  stream.Write(static_cast<uint8_t>(playerRacer.equipment.size()));

  for (const Item& item : playerRacer.equipment)
  {
    stream.Write(item);
  }

  stream.Write(playerRacer.character)
    .Write(playerRacer.mount)
    .Write(playerRacer.unk0);
}

void WriteRacer(SinkStream& stream, const Racer& racer)
{
  stream.Write(racer.isMaster)
    .Write(racer.member2)
    .Write(racer.level)
    .Write(racer.oid)
    .Write(racer.uid)
    .Write(racer.name)
    .Write(racer.isReady)
    .Write(racer.teamColor)
    .Write(racer.isHidden)
    .Write(racer.isNPC);

  if (racer.isNPC)
  {
    stream.Write(racer.npcTid.value());
  }
  else
  {
    WritePlayerRacer(stream, racer.avatar.value());
  }

  stream.Write(racer.unk8.unk0)
    .Write(racer.unk8.rent.mountUid)
    .Write(racer.unk8.rent.val1)
    .Write(racer.unk8.rent.val2);
  stream.Write(racer.pet);
  stream.Write(racer.guild.uid)
    .Write(racer.guild.val1)
    .Write(racer.guild.val2)
    .Write(racer.guild.name)
    .Write(racer.guild.guildRole)
    .Write(racer.guild.val5)
    .Write(racer.guild.val6);
  stream.Write(racer.unk9);
  stream.Write(racer.role)
    .Write(racer.unk11)
    .Write(racer.unk12)
    .Write(racer.gender);
}

void WriteRoomDescription(SinkStream& stream, const RoomDescription& roomDescription)
{
  stream.Write(roomDescription.name)
    .Write(roomDescription.maxPlayerCount)
    .Write(roomDescription.password)
    .Write(roomDescription.gameModeMaps)
    .Write(roomDescription.teamMode)
    .Write(roomDescription.mapBlockId)
    .Write(roomDescription.gameMode)
    .Write(roomDescription.missionId)
    .Write(roomDescription.unk6)
    .Write(roomDescription.skillBracket);
}

void AcCmdCREnterRoom::Write(
  const AcCmdCREnterRoom&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCREnterRoom::Read(
  AcCmdCREnterRoom& command,
  SourceStream& stream)
{
  stream.Read(command.characterUid)
    .Read(command.oneTimePassword)
    .Read(command.roomUid);
}

void AcCmdCREnterRoomOK::Write(
  const AcCmdCREnterRoomOK& command,
  SinkStream& stream)
{
  if (command.racers.size() > 10)
  {
    throw std::logic_error("Racers size is greater than 10.");
  }

  stream.Write(static_cast<uint32_t>(command.racers.size()));
  for (const auto& racer : command.racers)
  {
    WriteRacer(stream, racer);
  }

  stream.Write(command.isRoomWaiting)
    .Write(command.uid);

  WriteRoomDescription(stream, command.roomDescription);

  stream.Write(command.ffaWinStreak.characterUid)
    .Write(command.ffaWinStreak.winStreakCount);

  stream.Write(command.unk4)
    .Write(command.unk5)
    .Write(command.elapsedTime);

  if (command.roomDescription.teamMode == protocol::TeamMode::Team)
  {
    stream.Write(command.teamWinStreak.teamColor)
      .Write(command.teamWinStreak.winStreakCount)
      .Write(static_cast<uint8_t>(command.teamWinStreak.characterUids.size()));
    for (const data::Uid characterUid : command.teamWinStreak.characterUids)
    {
      stream.Write(characterUid);
    }
  }

  stream.Write(command.unk10)
    .Write(command.unk11)
    .Write(command.unk12)
    .Write(command.scrambleValue);
}

void AcCmdCREnterRoomOK::Read(
  AcCmdCREnterRoomOK&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCREnterRoomCancel::Write(
  const AcCmdCREnterRoomCancel&,
  SinkStream&)
{
}

void AcCmdCREnterRoomCancel::Read(
  AcCmdCREnterRoomCancel&,
  SourceStream&)
{
}

void AcCmdCREnterRoomNotify::Write(
  const AcCmdCREnterRoomNotify& command,
  SinkStream& stream)
{
  WriteRacer(stream, command.racer);
  stream.Write(command.averageTimeRecord);
}

void AcCmdCREnterRoomNotify::Read(
  AcCmdCREnterRoomNotify&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChangeRoomOptions::Write(
  const AcCmdCRChangeRoomOptions&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChangeRoomOptions::Read(
  AcCmdCRChangeRoomOptions& command,
  SourceStream& stream)
{
  stream.Read(command.optionsBitfield);
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::Name)
  {
    stream.Read(command.name);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::PlayerCount)
  {
    stream.Read(command.playerCount);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::Password)
  {
    stream.Read(command.password);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::GameMode)
  {
    stream.Read(command.gameMode);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::MapBlockId)
  {
    stream.Read(command.mapBlockId);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::NpcDifficulty)
  {
    stream.Read(command.npcDifficulty);
  }
}

void AcCmdCRChangeRoomOptionsNotify::Write(
  const AcCmdCRChangeRoomOptionsNotify& command,
  SinkStream& stream)
{
  stream.Write(command.optionsBitfield);
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::Name)
  {
    stream.Write(command.name);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::PlayerCount)
  {
    stream.Write(command.playerCount);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::Password)
  {
    stream.Write(command.password);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::GameMode)
  {
    stream.Write(command.gameMode);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::MapBlockId)
  {
    stream.Write(command.mapBlockId);
  }
  if ((uint16_t)command.optionsBitfield & (uint16_t)RoomOptionType::NpcDifficulty)
  {
    stream.Write(command.npcDifficulty);
  }
}

void AcCmdCRChangeRoomOptionsNotify::Read(
  AcCmdCRChangeRoomOptionsNotify&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChangeTeam::Write(
  const AcCmdCRChangeTeam&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChangeTeam::Read(
  AcCmdCRChangeTeam& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.teamColor);
}

void AcCmdCRChangeTeamOK::Write(
  const AcCmdCRChangeTeamOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.teamColor);
}

void AcCmdCRChangeTeamOK::Read(
  AcCmdCRChangeTeamOK&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChangeTeamNotify::Write(
  const AcCmdCRChangeTeamNotify& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.teamColor);
}

void AcCmdCRChangeTeamNotify::Read(
  AcCmdCRChangeTeamNotify&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRLeaveRoom::Write(
  const AcCmdCRLeaveRoom&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRLeaveRoom::Read(
  AcCmdCRLeaveRoom&,
  SourceStream&)
{
  // Empty
}
void AcCmdCRLeaveRoomOK::Write(
  const AcCmdCRLeaveRoomOK&,
  SinkStream&)
{
  // Empty
}

void AcCmdCRLeaveRoomOK::Read(
  AcCmdCRLeaveRoomOK&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRLeaveRoomNotify::Write(
  const AcCmdCRLeaveRoomNotify& command,
  SinkStream& stream)
{
  stream.Write(command.characterId);
  stream.Write(command.unk0);
}

void AcCmdCRLeaveRoomNotify::Read(
  AcCmdCRLeaveRoomNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented.");
}

void AcCmdCRStartRace::Write(
  const AcCmdCRStartRace&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRStartRace::Read(
  AcCmdCRStartRace& command,
  SourceStream& stream)
{
  uint8_t size;
  stream.Read(size);
  command.unk0.resize(size);
  for (auto& element : command.unk0)
  {
    stream.Read(element);
  }
}

void AcCmdCRStartRaceNotify::RaceRecord::Write(
  const RaceRecord& command,
  SinkStream& stream)
{
  stream.Write(command.mapBlockId)
   .Write(command.gameMode)
   .Write(command.teamMode)
   .Write(command.finalRecordMs);

  // Max 10 laps (3 sectors per lap * 10 laps)
  assert(command.lapRecords.size() <= 10);
  // Max (underlying protocol) count is 32 (0x20).
  constexpr auto SectorsPerLap = 3u;
  assert(command.lapRecords.size() * 3 <= 32);

  stream.Write(static_cast<uint8_t>(command.lapRecords.size() * SectorsPerLap));
  for (const auto& lapRecord : command.lapRecords)
  {
    stream.Write(lapRecord.sector1Ms)
      .Write(lapRecord.sector2Ms)
      .Write(lapRecord.sector3Ms);
  }

  if (command.teamMode == protocol::TeamMode::Single)
  {
    stream.Write(command.trainingRecord.totalNumberOfSpurs)
      .Write(command.trainingRecord.maximumContinuousSpurs)
      .Write(command.trainingRecord.numberOfPerfectSpurs)
      .Write(command.trainingRecord.perfectJumpMaximumCombo)
      .Write(command.trainingRecord.numberOfJumpObstacleCollisions)
      .Write(command.trainingRecord.clearedDifficulty);
  }

  stream.Write(command.member13);
}

void AcCmdCRStartRaceNotify::RaceRecord::Read(
  RaceRecord&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented.");
}

void AcCmdCRStartRaceNotify::Struct2::Write(
  const Struct2& command,
  SinkStream& stream)
{
  stream.Write(command.unk0)
    .Write(command.unk1)
    .Write(command.unk2)
    .Write(command.unk3);
}

void AcCmdCRStartRaceNotify::Struct2::Read(
  Struct2&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented.");
}

void AcCmdCRStartRaceNotify::ActiveSkillSet::Write(
  const ActiveSkillSet& command,
  SinkStream& stream)
{
  stream.Write(command.setId)
    .Write(command.unk1);

  stream.Write(static_cast<uint8_t>(
    command.skills.size()));
  for (const auto& element : command.skills)
  {
    stream.Write(element);
  }
}

void AcCmdCRStartRaceNotify::ActiveSkillSet::Read(
  ActiveSkillSet&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented.");
}

void AcCmdCRStartRaceNotify::Write(
  const AcCmdCRStartRaceNotify& command,
  SinkStream& stream)
{
  stream.Write(command.raceGameMode)
    .Write(command.raceTeamMode)
    .Write(command.hostOid)
    .Write(command.member4)
    .Write(command.raceMapBlockId);

  stream.Write(static_cast<uint8_t>(command.racers.size()));
  for (const auto& element : command.racers)
  {
    stream.Write(element.oid)
      .Write(element.name)
      .Write(element.unk2)
      .Write(element.unk3)
      .Write(element.p2dId)
      .Write(element.teamColor)
      .Write(element.controllerOid)
      .Write(element.aiRiderId);
  }

  stream.Write(
    boost::asio::detail::socket_ops::host_to_network_long(
      command.p2pRelayAddress))
    .Write(command.p2pRelayPort)
    .Write(command.unk6)
    .Write(command.raceRecord)
    .Write(command.unk10);

  stream.Write(command.raceMissionId)
    .Write(command.unk12)
    .Write(command.racerActiveSkillSet);

  stream.Write(command.isHorseInjuryEnabled)
    .Write(command.carnivalType)
    .Write(command.weatherType)
    .Write(command.unk17);

  stream.Write(static_cast<uint8_t>(command.unk18.size()));
  for (const auto& element : command.unk18)
  {
    stream.Write(element.unk0)
      .Write(static_cast<uint8_t>(element.unk1.size()));
    for (const auto& subElement : element.unk1)
    {
      stream.Write(subElement);
    }
  }
}

void AcCmdCRStartRaceNotify::Read(
  AcCmdCRStartRaceNotify&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRStartRaceCancel::Write(
  const AcCmdCRStartRaceCancel& command,
  SinkStream& stream)
{
  stream.Write(command.reason);
}

void AcCmdCRStartRaceCancel::Read(
  AcCmdCRStartRaceCancel&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdUserRaceTimer::Write(
  const AcCmdUserRaceTimer&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdUserRaceTimer::Read(
  AcCmdUserRaceTimer& command,
  SourceStream& stream)
{
  stream.Read(command.clientClock);
}

void AcCmdUserRaceTimerOK::Write(
  const AcCmdUserRaceTimerOK& command,
  SinkStream& stream)
{
  stream.Write(command.clientRaceClock)
    .Write(command.serverRaceClock);
}

void AcCmdUserRaceTimerOK::Read(
  AcCmdUserRaceTimerOK&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRLoadingComplete::Write(
  const AcCmdCRLoadingComplete&,
  SinkStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRLoadingComplete::Read(
  AcCmdCRLoadingComplete&,
  SourceStream&)
{
  // Empty.
}

void AcCmdCRLoadingCompleteNotify::Write(
  const AcCmdCRLoadingCompleteNotify& command,
  SinkStream& stream)
{
  stream.Write(command.oid);
}

void AcCmdCRLoadingCompleteNotify::Read(
  AcCmdCRLoadingCompleteNotify&,
  SourceStream&)
{
  throw std::logic_error("Not implemented.");
}

void AcCmdCRChat::Write(
  const AcCmdCRChat&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRChat::Read(
  AcCmdCRChat& command,
  SourceStream& stream)
{
  stream.Read(command.message)
    .Read(command.unknown);
}

void AcCmdCRChatNotify::Write(
  const AcCmdCRChatNotify& command,
  SinkStream& stream)
{
  stream.Write(command.message)
    .Write(command.author)
    .Write(command.isSystem);
}

void AcCmdCRChatNotify::Read(
  AcCmdCRChatNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRReadyRace::Write(
  const AcCmdCRReadyRace&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRReadyRace::Read(
  AcCmdCRReadyRace&,
  SourceStream&)
{
  // Empty.
}

void AcCmdCRReadyRaceNotify::Write(
  const AcCmdCRReadyRaceNotify& command,
  SinkStream& stream)
{
  stream.Write(command.characterUid)
    .Write(command.isReady);
}

void AcCmdCRReadyRaceNotify::Read(
  AcCmdCRReadyRaceNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceCountdown::Write(
  const AcCmdUserRaceCountdown& command,
  SinkStream& stream)
{
  stream.Write(command.raceStartTimestamp);
}

void AcCmdUserRaceCountdown::Read(
  AcCmdUserRaceCountdown&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceFinal::Write(
  const AcCmdUserRaceFinal&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceFinal::Read(
  AcCmdUserRaceFinal& command,
  SourceStream& stream)
{
  stream.Read(command.oid);

  uint32_t courseTime;
  stream.Read(courseTime);
  command.courseTime = std::chrono::milliseconds{courseTime};

  stream.Read(command.raceTrackProgress);
}

void AcCmdUserRaceFinalNotify::Write(
  const AcCmdUserRaceFinalNotify& command,
  SinkStream& stream)
{
  stream.Write(command.oid)
    .Write(command.courseTime);
}

void AcCmdUserRaceFinalNotify::Read(
  AcCmdUserRaceFinalNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRaceResult::Write(
  const AcCmdCRRaceResult&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRaceResult::Read(
  AcCmdCRRaceResult& command,
  SourceStream& stream)
{
  stream.Read(command.member1)
    .Read(command.gainedClassProgress)
    .Read(command.member3)
    .Read(command.member4)
    .Read(command.member5)
    .Read(command.member6)
    .Read(command.member7)
    .Read(command.member8)
    .Read(command.member9);

  uint8_t size{};
  stream.Read(size);

  //! Client is expected to send at most 32 (0x20) sector time values.
  //! TODO: Maybe client sends more if maps are modified for more laps.
  assert(size <= 32);
  //! Round down the size of the incoming array count to the nearest integer
  constexpr auto SectorsPerLap = 3;
  command.lapRecords.resize(
    static_cast<size_t>(
      std::floor(size / SectorsPerLap)));

  for (auto& lapRecord : command.lapRecords)
  {
    stream.Read(lapRecord.sector1Ms)
      .Read(lapRecord.sector2Ms)
      .Read(lapRecord.sector3Ms);
  }

  stream.Read(command.member11)
    .Read(command.member12)
    .Read(command.member13)
    .Read(command.member14);
}

void AcCmdCRRaceResultOK::Write(
  const AcCmdCRRaceResultOK& command,
  SinkStream& stream)
{
  stream.Write(command.recordReplay)
    .Write(command.resultKey)
    .Write(command.horseFatigue)
    .Write(command.member4)
    .Write(command.notifyEmblemUnlocked)
    .Write(command.currentCarrots);
}

void AcCmdCRRaceResultOK::Read(
  AcCmdCRRaceResultOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCRaceResultNotify::Write(
  const AcCmdRCRaceResultNotify& command,
  SinkStream& stream)
{
  stream.Write(static_cast<uint16_t>(command.scores.size()));
  for (const auto& score : command.scores)
  {
    stream.Write(score.uid)
      .Write(score.name)
      .Write(score.courseTime)
      .Write(score.member4)
      .Write(score.experience)
      .Write(score.member6)
      .Write(score.carrots)
      .Write(score.level)
      .Write(score.teamColor)
      .Write(score.member10)
      .Write(score.member11)
      .Write(score.member12)
      .Write(score.recordTimeDifference)
      .Write(score.levelProgress)
      .Write(score.horseClassProgress)
      .Write(score.achievements)
      .Write(score.bitset)
      .Write(score.mountName)
      .Write(score.growthPoints)
      .Write(score.horseClass)
      .Write(score.bonusCarrots)
      .Write(score.member22)
      .Write(score.raceRecord)
      .Write(score.trainingCarrotReward)
      .Write(score.member25)
      .Write(score.staminaDecRatio)
      .Write(score.member27);
  }

  stream.Write(command.racerActiveSkillSet);

  stream.Write(command.member3)
    .Write(command.member4);
}

void AcCmdRCRaceResultNotify::Read(
  AcCmdRCRaceResultNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRP2PResult::Write(
  const AcCmdCRP2PResult&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRP2PResult::Read(
  AcCmdCRP2PResult& command,
  SourceStream& stream)
{
  stream.Read(command.oid)
    .Read(command.member2);
  for (auto& podium : command.podium)
  {
    stream.Read(podium);
  }
}

void AcCmdUserRaceP2PResult::Write(
  const AcCmdUserRaceP2PResult&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceP2PResult::Read(
  AcCmdUserRaceP2PResult& command,
  SourceStream& stream)
{
  uint8_t size{};
  stream.Read(size);

  command.member1.resize(size);
  for (auto& value : command.member1)
  {
    stream.Read(value.oid)
      .Read(value.member2);
  }
}

void AcCmdGameRaceP2PResult::Write(
  const AcCmdGameRaceP2PResult& command,
  SinkStream& stream)
{
  stream.Write(static_cast<uint8_t>(
    command.member1.size()));

  for (auto& value : command.member1)
  {
    stream.Write(value.oid)
      .Write(value.member2);
  }
}

void AcCmdGameRaceP2PResult::Read(
  AcCmdGameRaceP2PResult&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRAwardStart::Write(
  const AcCmdCRAwardStart&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRAwardStart::Read(
  AcCmdCRAwardStart& command,
  SourceStream& stream)
{
  stream.Read(command.member1);
}

void AcCmdCRAwardEnd::Write(
  const AcCmdCRAwardEnd&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRAwardEnd::Read(
  AcCmdCRAwardEnd&,
  SourceStream&)
{
  // Empty.
}

void AcCmdRCAwardNotify::Write(
  const AcCmdRCAwardNotify& command,
  SinkStream& stream)
{
  stream.Write(command.member1);
}

void AcCmdRCAwardNotify::Read(
  AcCmdRCAwardNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRAwardEndNotify::Write(
  const AcCmdCRAwardEndNotify& command,
  SinkStream& stream)
{
  stream.Write(command.unk0);
}

void AcCmdCRAwardEndNotify::Read(
  AcCmdCRAwardEndNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRStarPointGet::Write(
  const AcCmdCRStarPointGet&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRStarPointGet::Read(
  AcCmdCRStarPointGet& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.unk1)
    .Read(command.gainedStarPoints);
}

void AcCmdCRStarPointGetOK::Write(
  const AcCmdCRStarPointGetOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.starPointValue)
    .Write(command.giveMagicItem);
}

void AcCmdCRStarPointGetOK::Read(
  AcCmdCRStarPointGetOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRequestSpur::Write(
  const AcCmdCRRequestSpur&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRequestSpur::Read(
  AcCmdCRRequestSpur& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.activeBoosters)
    .Read(command.comboBreak);
}

void AcCmdCRRequestSpurOK::Write(
  const AcCmdCRRequestSpurOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.activeBoosters)
    .Write(command.startPointValue)
    .Write(command.comboBreak);
}

void AcCmdCRRequestSpurOK::Read(
  AcCmdCRRequestSpurOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRHurdleClearResult::Write(
  const AcCmdCRHurdleClearResult&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRHurdleClearResult::Read(
  AcCmdCRHurdleClearResult& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.hurdleClearType);
}

void AcCmdCRHurdleClearResultOK::Write(
  const AcCmdCRHurdleClearResultOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.hurdleClearType)
    .Write(command.jumpCombo)
    .Write(command.unk3);
}

void AcCmdCRHurdleClearResultOK::Read(
  AcCmdCRHurdleClearResultOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRStartingRate::Write(
  const AcCmdCRStartingRate&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRStartingRate::Read(
  AcCmdCRStartingRate& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.unk1)
    .Read(command.boostGained);
}

void AcCmdCRRequestMagicItem::Write(
  const AcCmdCRRequestMagicItem&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRequestMagicItem::Read(
  AcCmdCRRequestMagicItem& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.member2);
}

void AcCmdCRRequestMagicItemOK::Write(
  const AcCmdCRRequestMagicItemOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.magicItemId)
    .Write(command.member3);
}

void AcCmdCRRequestMagicItemOK::Read(
  AcCmdCRRequestMagicItemOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRequestMagicItemNotify::Write(
  const AcCmdCRRequestMagicItemNotify& command,
  SinkStream& stream)
{
  stream.Write(command.magicItemId)
    .Write(command.characterOid);
}

void AcCmdCRRequestMagicItemNotify::Read(
  AcCmdCRRequestMagicItemNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceUpdatePos::Write(
  const AcCmdUserRaceUpdatePos&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceUpdatePos::Read(
  AcCmdUserRaceUpdatePos& command,
  SourceStream& stream)
{
  stream.Read(command.oid)
    .Read(command.position);

  for (auto& element : command.member3)
  {
    stream.Read(element);
  }

  stream.Read(command.member4)
    .Read(command.member5)
    .Read(command.progress)
    .Read(command.member7);
}

void AcCmdRCRoomCountdown::Write(
  const AcCmdRCRoomCountdown& command,
  SinkStream& stream)
{
  stream.Write(command.countdown)
    .Write(command.mapBlockId)
    .Write(command.bonusCourseType);
}

void AcCmdRCRoomCountdown::Read(
  AcCmdRCRoomCountdown&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCRoomCountdownCancel::Write(
  const AcCmdRCRoomCountdownCancel&,
  SinkStream&)
{
  // Empty.
}

void AcCmdRCRoomCountdownCancel::Read(
  AcCmdRCRoomCountdownCancel&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRChangeMasterNotify::Write(
  const AcCmdCRChangeMasterNotify& command,
  SinkStream& stream)
{
  stream.Write(command.masterUid);
}

void AcCmdCRChangeMasterNotify::Read(
  AcCmdCRChangeMasterNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRelayCommand::Write(
  const AcCmdCRRelayCommand&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRelayCommand::Read(
  AcCmdCRRelayCommand& command,
  SourceStream& stream)
{
  stream.Read(command.member1)
    .Read(command.member2);
}

void AcCmdCRRelayCommandNotify::Write(
  const AcCmdCRRelayCommandNotify& command,
  SinkStream& stream)
{
  stream.Write(command.member1);
  stream.Write(command.member2);
}

void AcCmdCRRelayCommandNotify::Read(
  AcCmdCRRelayCommandNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRelay::Write(
  const AcCmdCRRelay&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRelay::Read(
  AcCmdCRRelay& command,
  SourceStream& stream)
{
  stream.Read(command.fromOid)
    .Read(command.toOid)
    .Read(command.payloadType);

  uint16_t bufferSize;
  stream.Read(bufferSize);
  command.data.resize(bufferSize);

  for (uint8_t& datum : command.data)
  {
    stream.Read(datum);
  }

  // Parse command parameters
  const std::span<const std::byte> payloadData = std::as_bytes(
    std::span{command.data});
  SourceStream payload(payloadData);

  switch (command.payloadType)
  {
    case protocol::relay::RelayCommandId::Snapshot:
    {
      // Racer snapshot
      // Payload size for snapshot is 56 bytes.
      // TODO: if assertion fails, will it break anything with the RaceDirector live?
      assert(payload.Size() == 56);

      payload.Read(command.snapshot.racerOid)
        .Read(command.snapshot.networkTickCounter)
        .Read(command.snapshot.animationState)
        .Read(command.snapshot.mountState);

      command.snapshot.unidentifiedData.resize(8);
      payload.Read(command.snapshot.unidentifiedData.data(), 8);

      payload.Read(command.snapshot.position)
        .Read(command.snapshot.rotation.X)
        .Read(command.snapshot.rotation.Y)
        .Read(command.snapshot.rotation.Z)
        .Read(command.snapshot.rotation.W)
        .Read(command.snapshot.forwardSpeed)
        .Read(command.snapshot.reverseSpeed)
        .Read(command.snapshot.turningRate);
      break;
    }
    case protocol::relay::RelayCommandId::SyncProgress:
    {
      // Sync progress
      payload.Read(command.syncProgress.racerOid)
        .Read(command.syncProgress.lapCount)
        .Read(command.syncProgress.lapProgress);
      break;
    }
    case protocol::relay::RelayCommandId::SetTargetStateEnabled:
    case protocol::relay::RelayCommandId::SetTargetStateDisabled:
    {
      // Set target state
      if (command.payloadType == protocol::relay::RelayCommandId::SetTargetStateEnabled)
        command.setTargetState.targetLocked = true;
      
      payload.Read(command.setTargetState.magicEffectId)
        .Read(command.setTargetState.invokerRacerOid)
        .Read(command.setTargetState.targetRacerOid);
      break;
    }
    case protocol::relay::RelayCommandId::NetSetState:
    {
      payload.Read(command.netSetState.racerOid)
        .Read(command.netSetState.state.val1)
        .Read(command.netSetState.state.val2);
      break;
    }
    case protocol::relay::RelayCommandId::NetSetLayerAnimation:
    {
      // Net set layer animation (braking/stopping)
      payload.Read(command.netSetLayerAnimation.racerOid)
        .Read(command.netSetLayerAnimation.layerAnimation);
      break;
    }
    case protocol::relay::RelayCommandId::SyncGoalIn:
    {
      // Sync goal in (cross the finish line/DNF)
      uint32_t raceTimeMs{};
      payload.Read(command.syncGoalIn.racerOid)
        .Read(raceTimeMs)
        .Read(command.syncGoalIn.raceTrackProgress);
      command.syncGoalIn.raceTimeMs = std::chrono::milliseconds{raceTimeMs};
      break;
    }
    case protocol::relay::RelayCommandId::SpurLevel:
    {
      // Spur level
      payload.Read(command.spurLevel.racerOid)
        .Read(command.spurLevel.successiveSpurCount);
      break;
    }
    case protocol::relay::RelayCommandId::SlidingMotion:
    {
      // Sliding motion
      payload.Read(command.slidingMotion.racerOid)
        .Read(command.slidingMotion.isSliding)
        .Read(command.slidingMotion.slidingAngle);
      break;
    }
    case protocol::relay::RelayCommandId::BroadcastCharacterUid:
    {
      // Self character uid
      payload.Read(command.broadcastCharacterUid.selfCharacterUid);
      break;
    }
    case protocol::relay::RelayCommandId::ResetPosOther:
    {
      // Reset pos other
      payload.Read(command.resetPosOther.affectedOid)
        .Read(command.resetPosOther.right)
        .Read(command.resetPosOther.up)
        .Read(command.resetPosOther.forward)
        .Read(command.resetPosOther.position);
      break;
    }
    default:
    {
      // Do not process unknown payload
      break;
    }
  }
}

void AcCmdCRRelayNotify::Write(
  const AcCmdCRRelayNotify& command,
  SinkStream& stream)
{
  stream.Write(command.fromOid)
    .Write(command.toOid)
    .Write(command.payloadType);

  stream.Write(static_cast<uint16_t>(command.data.size()));
  for (const uint8_t datum : command.data)
  {
    stream.Write(datum);
  }
}

void AcCmdCRRelayNotify::Read(
  AcCmdCRRelayNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCTeamSpurGauge::Write(
  const AcCmdRCTeamSpurGauge& command,
  SinkStream& stream)
{
  stream.Write(command.team)
    .Write(command.currentPoints)
    .Write(command.newPoints)
    .Write(command.markerSpeed)
    .Write(command.reserved1)
    .Write(command.unk5);
}

void AcCmdRCTeamSpurGauge::Read(
  AcCmdRCTeamSpurGauge&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");  
}

void AcCmdUserRaceActivateInteractiveEvent::Write(
  const AcCmdUserRaceActivateInteractiveEvent& command,
  SinkStream& stream)
{
  stream.Write(command.member1)
    .Write(command.characterOid)
    .Write(command.member3);
}

void AcCmdUserRaceActivateInteractiveEvent::Read(
  AcCmdUserRaceActivateInteractiveEvent& command,
  SourceStream& stream)
{
  stream.Read(command.member1)
    .Read(command.member3);
}

void AcCmdUserRaceActivateEvent::Write(
  const AcCmdUserRaceActivateEvent& command,
  SinkStream& stream)
{
  stream.Write(command.eventId);
}

void AcCmdUserRaceActivateEvent::Read(
  AcCmdUserRaceActivateEvent& command,
  SourceStream& stream)
{
  stream.Read(command.eventId);
}

void AcCmdUserRaceActivateEventNotify::Write(
  const AcCmdUserRaceActivateEventNotify& command,
  SinkStream& stream)
{
  stream.Write(command.eventId)
    .Write(command.characterOid);
}

void AcCmdUserRaceActivateEventNotify::Read(
  AcCmdUserRaceActivateEventNotify& command,
  SourceStream& stream)
{
  stream.Read(command.eventId)
    .Read(command.characterOid);
}

void AcCmdUserRaceDeactivateEvent::Write(
  const AcCmdUserRaceDeactivateEvent& command,
  SinkStream& stream)
{
  stream.Write(command.eventId);
}

void AcCmdUserRaceDeactivateEvent::Read(
  AcCmdUserRaceDeactivateEvent& command,
  SourceStream& stream)
{
  stream.Read(command.eventId);
}

void AcCmdUserRaceDeactivateEventNotify::Write(
  const AcCmdUserRaceDeactivateEventNotify& command,
  SinkStream& stream)
{
  stream.Write(command.eventId)
    .Write(command.characterOid);
}

void AcCmdUserRaceDeactivateEventNotify::Read(
  AcCmdUserRaceDeactivateEventNotify& command,
  SourceStream& stream)
{
  stream.Read(command.eventId)
    .Read(command.characterOid);
}

void AcCmdCRUseMagicItem::Write(
  const AcCmdCRUseMagicItem&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRUseMagicItem::Read(
  AcCmdCRUseMagicItem& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid);
  stream.Read(command.magicItemId);

  switch(command.magicItemId)
  {
    // Cases 0xA and 0xB (Ice Wall) write 2x [3x floats]
    // (likely position and rotation)
    // and then fallthrough to read uint16_t vector
    case 0xa:
    case 0xb:
    {
      auto& optional1 = command.iceWallProperties.emplace();
      for (auto& element : optional1.member1)
      {
        stream.Read(element);
      }
      for (auto& element : optional1.member2)
      {
        stream.Read(element);
      }
      [[fallthrough]];
    }
    case 0x2:
    case 0x3:
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    {
      uint8_t size;
      stream.Read(size);
      command.targetList.resize(size);
      for (auto& element : command.targetList)
      {
        stream.Read(element);
      }
      break;
    }
  }

  stream.Read(command.unk3);
  switch (command.magicItemId)
  {
    case 0x2:
    case 0x3:
    case 0xe:
    case 0xf:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    {
      stream.Read(command.optional3.emplace().member1)
        .Read(command.optional3.value().member2);
      break;
    }
  }
}

void AcCmdCRUseMagicItemCancel::Write(
  const AcCmdCRUseMagicItemCancel&,
  SinkStream&)
{
  // Empty
}

void AcCmdCRUseMagicItemCancel::Read(
  AcCmdCRUseMagicItemCancel&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRUseMagicItemOK::Write(
  const AcCmdCRUseMagicItemOK& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid);
  stream.Write(command.magicItemId);

  switch(command.magicItemId)
  {
    // Case 0xA and 0xB write 2x [3x floats]
    // and then fallthrough to read uint16_t vector
    case 0xa:
    case 0xb:
      // TODO: is this correct?
      // Assert that optional1 has value
      assert(command.iceWallProperties.has_value());

      for (auto& element : command.iceWallProperties.value().member1)
      {
        stream.Write(element);
      }
      for (auto& element : command.iceWallProperties.value().member2)
      {
        stream.Write(element);
      }
      [[fallthrough]];
    case 0x2:
    case 0x3:
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    {
      // Expects vector size followed by uint16_t vector itself
      stream.Write(static_cast<uint8_t>(command.targetList.size()));
      for (auto& element : command.targetList)
      {
        stream.Write(element);
      }
      break;
    }
    default:
    {
      break;
    }
  }

  stream.Write(command.effectInstanceId)
    .Write(command.unk4);
}

void AcCmdCRUseMagicItemOK::Read(
  AcCmdCRUseMagicItemOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRUseItemSlotOK::Write(
  const AcCmdCRUseItemSlotOK& command,
  SinkStream& stream)
{
  stream.Write(command.magicItemId)
    .Write(command.characterOid);
}

void AcCmdCRUseItemSlotOK::Read(
  AcCmdCRUseItemSlotOK&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRUseItemSlotNotify::Write(
  const AcCmdCRUseItemSlotNotify& command,
  SinkStream& stream)
{
  stream.Write(command.magicItemId)
    .Write(command.unk1)
    .Write(command.characterOid);
}

void AcCmdGameRaceItemSpawn::Write(
  const AcCmdGameRaceItemSpawn& command,
  SinkStream& stream)
{
  stream.Write(command.itemId)
    .Write(command.itemType);

  for (const float& axis : command.position)
  {
    stream.Write(axis);
  }

  for (const float& axis : command.orientation)
  {
    stream.Write(axis);
  }

  stream.Write(command.sizeLevel)
    .Write(command.removeDelay);
}

void AcCmdGameRaceItemSpawn::Read(
  AcCmdGameRaceItemSpawn&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceItemGet::Write(
  const AcCmdUserRaceItemGet&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdUserRaceItemGet::Read(
  AcCmdUserRaceItemGet& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.itemDeckId)
    .Read(command.unk3);
}

void AcCmdGameRaceItemGet::Write(
  const AcCmdGameRaceItemGet& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.itemId)
    .Write(command.itemType);
}

void AcCmdGameRaceItemGet::Read(
  AcCmdGameRaceItemGet& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.itemId)
    .Read(command.itemType);
}

void AcCmdGameQuestItemSpawn::Write(
  const AcCmdGameQuestItemSpawn& command,
  SinkStream& stream)
{
  stream.Write(command.itemId)
    .Write(command.questItemId)
    .Write(command.itemType);

  for (const float& axis : command.position)
  {
    stream.Write(axis);
  }

  for (const float& axis : command.orientation)
  {
    stream.Write(axis);
  }

  stream.Write(command.sizeLevel)
    .Write(command.removeDelay);
}

void AcCmdGameQuestItemSpawn::Read(
  AcCmdGameQuestItemSpawn&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdGameQuestItemGet::Write(
  const AcCmdGameQuestItemGet& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.itemId)
    .Write(command.questItemId)
    .Write(command.itemType);
}

void AcCmdGameQuestItemGet::Read(
  AcCmdGameQuestItemGet& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.itemId)
    .Read(command.questItemId)
    .Read(command.itemType);
}

// Magic Targeting Commands Implementation
void AcCmdCRStartMagicTarget::Read(
  AcCmdCRStartMagicTarget& command,
  SourceStream& stream)
{
  stream.Read(command.effectInstanceId)
    .Read(command.casterOid)
    .Read(command.targetOid)
    .Read(command.targetOid2);
}

void AcCmdCRChangeMagicTarget::Read(
  AcCmdCRChangeMagicTarget& command,
  SourceStream& stream)
{
  stream.Read(command.effectInstanceId)
    .Read(command.casterOid)
    .Read(command.targetOid)
    .Read(command.targetOid2);
}

void AcCmdCRChangeMagicTargetNotify::Write(
  const AcCmdCRChangeMagicTargetNotify& command,
  SinkStream& stream)
{
  stream.Write(command.effectInstanceId)
    .Write(command.casterOid)
    .Write(command.targetOid)
    .Write(command.targetOid2);
}

void AcCmdCRChangeMagicTargetNotify::Read(
  AcCmdCRChangeMagicTargetNotify& command,
  SourceStream& stream)
{
  stream.Read(command.effectInstanceId)
    .Read(command.casterOid)
    .Read(command.targetOid)
    .Read(command.targetOid2);
}

void AcCmdCRChangeMagicTargetOK::Write(
  const AcCmdCRChangeMagicTargetOK& command,
  SinkStream& stream)
{
  stream.Write(command.effectInstanceId)
    .Write(command.casterOid)
    .Write(command.targetOid)
    .Write(command.targetOid2);
}

void AcCmdCRChangeMagicTargetCancel::Write(
  const AcCmdCRChangeMagicTargetCancel& command,
  SinkStream& stream)
{
  stream.Write(command.effectInstanceId)
    .Write(command.casterOid)
    .Write(command.targetOid)
    .Write(command.targetOid2);
}

void AcCmdRCRemoveMagicTarget::Write(
  const AcCmdRCRemoveMagicTarget& command,
  SinkStream& stream)
{
  stream.Write(command.effectInstanceId)
    .Write(command.casterOid)
    .Write(command.targetOid)
    .Write(command.targetOid2);
}

void AcCmdRCMagicExpire::Write(
  const AcCmdRCMagicExpire& command,
  SinkStream& stream)
{
  stream.Write(command.magicType);
  stream.Write(command.firstObstacleInstanceId);
  stream.Write(command.obstacleInstanceCount);
  stream.Write(command.breakdown);
}

void AcCmdCRUseMagicItemNotify::Write(
  const AcCmdCRUseMagicItemNotify& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid);
  stream.Write(command.magicItemId);

  switch(command.magicItemId)
  {
    // Cases 0xA and 0xB (Ice Wall) write 2x [3x floats]
    // (likely position and rotation)
    // and then fallthrough to write uint16_t vector
    case 0xa:
    case 0xb:
      assert(command.iceWallProperties.has_value());
      for (auto& element : command.iceWallProperties.value().member1)
      {
        stream.Write(element);
      }
      for (auto& element : command.iceWallProperties.value().member2)
      {
        stream.Write(element);
      }
      [[fallthrough]];
    case 0x2:
    case 0x3:
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x13:
    {
      // Expects vector size followed by uint16_t vector itself
      stream.Write(static_cast<uint8_t>(command.targetList.size()));
      for (auto& element : command.targetList)
      {
        stream.Write(element);
      }
      break;
    }
    default:
    {
      break;
    }
  }
  
  stream.Write(command.effectInstanceId)
    .Write(command.unk4);
}

void AcCmdCRUseMagicItemNotify::Read(
  AcCmdCRUseMagicItemNotify& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid);
  stream.Read(command.magicItemId);

  switch(command.magicItemId)
  {
    // Case 0xA and 0xB read 2x [3x floats]
    // and then fallthrough to read uint16_t vector
    case 0xa:
    case 0xb:
      for (auto& element : command.iceWallProperties.emplace().member1)
      {
        stream.Read(element);
      }
      for (auto& element : command.iceWallProperties.value().member2)
      {
        stream.Read(element);
      }
      [[fallthrough]];
    case 0x2:
    case 0x3:
    case 0xc:
    case 0xd:
    case 0xe:
    case 0xf:
    case 0x11:
    case 0x12:
    case 0x13:
    {
      uint8_t size;
      stream.Read(size);
      command.targetList.resize(size);
      for (auto& element : command.targetList)
      {
        stream.Read(element);
      }
      break;
    }
    default:
    {
      break;
    }
  }

  stream.Read(command.effectInstanceId)
    .Read(command.unk4);
}

void AcCmdRCTriggerActivate::Write(
  const AcCmdRCTriggerActivate& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.triggerType)
    .Write(command.triggerValue)
    .Write(command.duration);
}

void AcCmdRCTriggerActivate::Read(
  AcCmdRCTriggerActivate& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.triggerType)
    .Read(command.triggerValue)
    .Read(command.duration);
}

void AcCmdCRActivateSkillEffect::Write(
  const AcCmdCRActivateSkillEffect& command,
  SinkStream& stream)
{
  stream.Write(command.targetOid)
    .Write(command.effectId)
    .Write(command.attackerOid)
    .Write(command.effectInstanceId)
    .Write(command.unk2);
}

void AcCmdCRActivateSkillEffect::Read(
  AcCmdCRActivateSkillEffect& command,
  SourceStream& stream)
{
  stream.Read(command.targetOid)
    .Read(command.effectId)
    .Read(command.attackerOid)
    .Read(command.effectInstanceId)
    .Read(command.unk2);
}

void AcCmdRCAddSkillEffect::Write(
  const AcCmdRCAddSkillEffect& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.effectId)
    .Write(command.targetOid)
    .Write(command.attackerOid)
    .Write(command.unk2)
    .Write(command.unk3);

  switch(command.effectId)
  {
    case 2:
    case 3:
      stream.Write(command.shieldEffect.value().unk0)
        .Write(command.shieldEffect.value().unk1);
      break;
    case 4:
    case 5:
    case 6:
    case 7:
    case 22:
    case 23:
      stream.Write(command.boostEffectMs.value());
      break;
  }
}

void AcCmdRCAddSkillEffect::Read(
  AcCmdRCAddSkillEffect& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.effectId)
    .Read(command.targetOid)
    .Read(command.attackerOid)
    .Read(command.unk2)
    .Read(command.unk3);
  
  switch(command.effectId)
  {
    case 2:
    case 3:
      stream.Read(command.shieldEffect.emplace().unk0)
        .Read(command.shieldEffect.value().unk1);
      break;
    case 4:
    case 5:
    case 6:
    case 7:
    case 22:
    case 23:
      stream.Read(command.boostEffectMs.emplace());
      break;
  }
}

void AcCmdRCRemoveSkillEffect::Write(
  const AcCmdRCRemoveSkillEffect& command,
  SinkStream& stream)
{
  stream.Write(command.characterOid)
    .Write(command.effectId)
    .Write(command.targetOid)
    .Write(command.unk1);
}

void AcCmdRCRemoveSkillEffect::Read(
  AcCmdRCRemoveSkillEffect& command,
  SourceStream& stream)
{
  stream.Read(command.characterOid)
    .Read(command.effectId)
    .Read(command.targetOid)
    .Read(command.unk1);
}

void AcCmdCRChangeSkillCardPresetID::Write(
  const AcCmdCRChangeSkillCardPresetID&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRChangeSkillCardPresetID::Read(
  AcCmdCRChangeSkillCardPresetID& command,
  SourceStream& stream)
{
  // Command provides gamemode as uint32_t, recast it to its enum
  uint32_t commandGameMode;
  stream.Read(command.setId)
    .Read(commandGameMode);
  command.gamemode = static_cast<GameMode>(commandGameMode);
}

void AcCmdRCCreateObstacle::Write(
  const AcCmdRCCreateObstacle& command,
  SinkStream& stream)
{
  stream.Write(command.unk0)
    .Write(command.unk1)
    .Write(command.unk2);
  for (const float& value : command.position)
  {
    stream.Write(value);
  }
}

void AcCmdRCObstacleStatus::Write(
  const AcCmdRCObstacleStatus& command,
  SinkStream& stream)
{
  stream.Write(command.unk0)
    .Write(command.deactivate)
    .Write(command.unk2);
}

void AcCmdUserRaceDeleteNotify::Write(
  const AcCmdUserRaceDeleteNotify& command,
  SinkStream& stream)
{
  stream.Write(command.racerOid);
}

void AcCmdUserRaceDeleteNotify::Read(
  AcCmdUserRaceDeleteNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRKick::Write(
  const AcCmdCRKick&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRKick::Read(
  AcCmdCRKick& command,
  SourceStream& stream)
{
  stream.Read(command.characterUid);
}

void AcCmdCRKickNotify::Write(
  const AcCmdCRKickNotify& command,
  SinkStream& stream)
{
  stream.Write(command.characterUid);
}

void AcCmdCRKickNotify::Read(
  AcCmdCRKickNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCTimeoutCareUser::Write(
  const AcCmdRCTimeoutCareUser& command,
  SinkStream& stream)
{
  stream.Write(command.characterUid);
}

void AcCmdRCTimeoutCareUser::Read(
  AcCmdRCTimeoutCareUser&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCAchievementUpdateNotify::Write(
  const AcCmdRCAchievementUpdateNotify& command,
  SinkStream& stream)
{
  stream.Write(command.achievementTid)
    .Write(command.objectiveProgress)
    .Write(command.carrotBalance);
}

void AcCmdRCAchievementUpdateNotify::Read(
  AcCmdRCAchievementUpdateNotify&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRTriggerizeAct::Write(
  const AcCmdCRTriggerizeAct& command,
  SinkStream& stream)
{
  stream.Write(command.unk0)
    .Write(command.unk1)
    .Write(command.unk2);
}

void AcCmdCRTriggerizeAct::Read(
  AcCmdCRTriggerizeAct& command,
  SourceStream& stream)
{
  stream.Read(command.unk0)
    .Read(command.unk1)
    .Read(command.unk2);
}

void AcCmdRCCreateItem::Write(
  const AcCmdRCCreateItem& command,
  SinkStream& stream)
{
  stream.Write(command.itemId)
    .Write(command.itemType)
    .Write(command.position)
    .Write(command.spawnStyle)
    .Write(command.spawnerId)
    .Write(command.sizeLevel);
}

void AcCmdRCCreateItem::Read(
  AcCmdRCCreateItem&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCUpdateGameMoney::Write(
  const AcCmdRCUpdateGameMoney& command,
  SinkStream& stream)
{
  stream.Write(command.carrotBalance)
    .Write(command.unk1)
    .Write(command.unk2);
}

void AcCmdRCUpdateGameMoney::Read(
  AcCmdRCUpdateGameMoney&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdRCGameCreateClientItem::Write(
  const AcCmdRCGameCreateClientItem& command,
  SinkStream& stream)
{
  stream.Write(command.racerOid)
    .Write(command.unk1);
}

void AcCmdRCGameCreateClientItem::Read(
  AcCmdRCGameCreateClientItem&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRGameCreateClientItem::Write(
  const AcCmdCRGameCreateClientItem&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRGameCreateClientItem::Read(
  AcCmdCRGameCreateClientItem& command,
  SourceStream& stream)
{
  stream.Read(command.someonesOid)
    .Read(command.unk1)
    .Read(command.position);

  for (auto& element : command.unk3)
  {
    stream.Read(element);
  }
}

void AcCmdRCObtainEgg::Write(
  const AcCmdRCObtainEgg& command,
  SinkStream& stream)
{
  stream.Write(command.characterUid)
    .Write(command.ItemUid)
    .Write(command.ItemTid);
}

void AcCmdRCObtainEgg::Read(
  AcCmdRCObtainEgg&,
  SourceStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRestartRace::Write(
  const AcCmdCRRestartRace&,
  SinkStream&)
{
  throw std::runtime_error("Not implemented");
}

void AcCmdCRRestartRace::Read(
  AcCmdCRRestartRace&,
  SourceStream&)
{
  // Empty
}

} // namespace server::protocol
