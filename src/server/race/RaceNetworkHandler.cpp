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

#include "server/race/MagicSystem.hpp"
#include "server/race/RaceNetworkHandler.hpp"
#include "server/system/InjuryRules.hpp"
#include "server/system/PotentialSystem.hpp"

#include "server/ServerInstance.hpp"

#include <libserver/data/helper/ProtocolHelper.hpp>
#include <libserver/util/Util.hpp>

#include <boost/container_hash/hash.hpp>
#include <spdlog/spdlog.h>
#include <spdlog/fmt/bin_to_hex.h>
#include <spdlog/fmt/ranges.h>

#include <bitset>
#include <ranges>

namespace server
{

namespace
{
uint32_t GetRaceWeatherType(
  const registry::SystemContentRegistry& systemContent,
  const registry::WeatherRegistry& weather)
{
  // Weather types.
  constexpr uint32_t NoWeather = 0;
  constexpr uint32_t SnowLight = 1;
  constexpr uint32_t SnowModerate = 2;
  constexpr uint32_t SnowHeavy = 4;

  constexpr uint32_t InGameWeatherKey = 66;
  constexpr uint32_t ForceMatchWeatherKey = 67;

  // 0:Not specified, 1:Light snow, 2:Moderate snow, 3:Heavy snow, -1:No snow
  switch (systemContent.GetValue(InGameWeatherKey).value_or(0))
  {
    case 1: return SnowLight;
    case 2: return SnowModerate;
    case 3: return SnowHeavy;
    case -1: return NoWeather;
    default: break;
  }

  // 0:Not specified, 1:No snow, 2:Light snow 01, 3:Light snow 02,
  // 4:Moderate snow, 5:Heavy snow (forecast levels), 6:Random every race.
  constexpr int32_t RandomEveryRace = 6;
  const int32_t forcedLevel = systemContent.GetValue(ForceMatchWeatherKey).value_or(0);
  if (forcedLevel == RandomEveryRace)
    return weather.RollRandomRaceWeather();

  const auto today = util::TimePointToLocalDateTime(util::Clock::now());
  const auto todaySeed = static_cast<uint32_t>(today.years) * 10000
    + today.months * 100 + today.days;

  const uint32_t level = forcedLevel >= 1 && forcedLevel <= 5
    ? static_cast<uint32_t>(forcedLevel)
    : weather.RollForecastLevel(todaySeed);

  return weather.RollRaceWeather(level);
}

bool IsHorseInjuryEnabled(const protocol::GameMode gameMode)
{
  return gameMode == protocol::GameMode::Speed
    || gameMode == protocol::GameMode::Magic;
}

} // anon namespace

RaceNetworkHandler::RaceNetworkHandler(ServerInstance& serverInstance)
  : _serverInstance(serverInstance)
  , _commandServer(*this)
{
  _commandServer.RegisterCommandHandler<protocol::AcCmdCREnterRoom>(
    [this](ClientId clientId, const auto& message)
    {
      HandleEnterRoom(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeRoomOptions>(
    [this](ClientId clientId, const auto& message)
    {
      HandleChangeRoomOptions(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeTeam>(
    [this](ClientId clientId, const auto& message)
    {
      HandleChangeTeam(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRLeaveRoom>(
    [this](ClientId clientId, const auto&)
    {
      HandleLeaveRoom(clientId);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRStartRace>(
    [this](ClientId clientId, const auto& message)
    {
      HandleStartRace(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceTimer>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRaceTimer(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRLoadingComplete>(
    [this](ClientId clientId, const auto& message)
    {
      HandleLoadingComplete(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRReadyRace>(
    [this](ClientId clientId, const auto& message)
    {
      HandleReadyRace(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceFinal>(
    [this](ClientId clientId, const auto& message)
    {
      HandleUserRaceFinal(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRMountInjuryPlayEvent>(
    [this](ClientId clientId, const auto& message)
    {
      HandleMountInjuryPlayEvent(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRaceResult>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRaceResult(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRP2PResult>(
    [this](ClientId clientId, const auto& message)
    {
      HandleP2PRaceResult(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceP2PResult>(
    [this](ClientId clientId, const auto& message)
    {
      HandleP2PUserRaceResult(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRAwardStart>(
    [this](ClientId clientId, const auto& message)
    {
      HandleAwardStart(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRAwardEnd>(
    [this](ClientId clientId, const auto& message)
    {
      HandleAwardEnd(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRStarPointGet>(
    [this](ClientId clientId, const auto& message)
    {
      HandleStarPointGet(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestSpur>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRequestSpur(clientId, message);
      HandleTeamGauge(clientId);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRHurdleClearResult>(
    [this](ClientId clientId, const auto& message)
    {
      HandleHurdleClearResult(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRStartingRate>(
    [this](ClientId clientId, const auto& message)
    {
      HandleStartingRate(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceUpdatePos>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRaceUserPos(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChat>(
    [this](ClientId clientId, const auto& message)
    {
      HandleChat(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRelayCommand>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRelayCommand(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRelay>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRelay(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceActivateInteractiveEvent>(
    [this](ClientId clientId, const auto& message)
    {
      HandleUserRaceActivateInteractiveEvent(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceActivateEvent>(
    [this](ClientId clientId, const auto& message)
     {
       HandleUserRaceActivateEvent(clientId, message);
     });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceDeactivateEvent>(
    [this](ClientId clientId, const auto& message)
    {
      HandleUserRaceDeactivateEvent(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestMagicItem>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRequestMagicItem(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUseMagicItem>(
    [this](ClientId clientId, const auto& message)
    {
      HandleUseMagicItem(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdUserRaceItemGet>(
    [this](ClientId clientId, const auto& message)
    {
      HandleUserRaceItemGet(clientId, message);
    });

  // Magic Targeting Commands for Bolt System
  _commandServer.RegisterCommandHandler<protocol::AcCmdCRStartMagicTarget>(
    [this](ClientId clientId, const auto& message)
    {
      HandleStartMagicTarget(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeMagicTarget>(
    [this](ClientId clientId, const auto& message)
    {
      HandleChangeMagicTarget(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRActivateSkillEffect>(
    [this](ClientId clientId, const auto& message)
    {
      HandleActivateSkillEffect(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeSkillCardPresetID>(
    [this](ClientId clientId, const auto& message)
    {
      HandleChangeSkillCardPresetId(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCROpCmd>(
    [this](ClientId clientId, const auto& message)
    {
      HandleOpCmd(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRInviteUser>(
    [this](ClientId clientId, const auto& message)
    {
      HandleInviteUser(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestUser>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRequestUser(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRKick>(
    [this](ClientId clientId, const auto& message)
    {
      HandleKickUser(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRTriggerizeAct>(
    [this](ClientId clientId, const auto& message)
    {
      HandleTriggerizeAct(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRGameCreateClientItem>(
    [this](ClientId clientId, const auto& message)
    {
      HandleGameCreateClientItem(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdRCMissionEvent>(
    [this](ClientId clientId, const auto& command)
    {
      HandleMissionEvent(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRestartRace>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRestartRace(clientId, command);
    });
}

void RaceNetworkHandler::Initialize()
{
  spdlog::debug(
    "Race server listening on {}:{}",
    GetConfig().listen.address.to_string(),
    GetConfig().listen.port);

  _commandServer.BeginHost(GetConfig().listen.address, GetConfig().listen.port);

  ScheduleHorseLuckCheck();
}

void RaceNetworkHandler::ScheduleHorseLuckCheck() noexcept
{
  _scheduler.Queue(
    [this]()
    {
      try
      {
        RunHorseLuckCheck();
      }
      catch (const std::exception& x)
      {
        spdlog::error("Horse luck check failed: {}", x.what());
      }

      ScheduleHorseLuckCheck();
    },
    Scheduler::Clock::now() + HorseSystem::HorseLuckCheckInterval);
}

void RaceNetworkHandler::RunHorseLuckCheck()
{
  const auto now = data::Clock::now();

  std::scoped_lock lock(_clientsMutex);
  for (auto& [clientId, clientContext] : _clients)
  {
    if (not clientContext.isAuthenticated
      || clientContext.characterUid == data::InvalidUid
      || now < clientContext.nextHorseLuckCheck)
    {
      continue;
    }

    clientContext.nextHorseLuckCheck = GetServerInstance().GetHorseSystem().RefreshHorseLuck(
      clientContext.characterUid,
      [this, clientId, characterUid = clientContext.characterUid](const data::Horse& horse)
      {
        protocol::AcCmdRCUpdateMountInfoNotify notify{
          .characterUid = characterUid,
          .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::SomethingWithHorseLuck};
        protocol::BuildProtocolHorse(notify.horse, horse);

        _commandServer.QueueCommand<decltype(notify)>(
          clientId,
          [notify]()
          {
            return notify;
          });
      });
  }
}

void RaceNetworkHandler::Terminate()
{
  _commandServer.EndHost();
}

void RaceNetworkHandler::Tick()
{
  try
  {
    _scheduler.Tick();
  }
  catch (const std::exception& x)
  {
    spdlog::error("Exception ticking a race scheduler: {}", x.what());
  }

  std::scoped_lock lock(_raceInstancesMutex);
  for (auto& raceInstance : _raceInstances | std::views::values)
  {
    try
    {
      raceInstance.Tick();
    }
    catch (const std::exception& x)
    {
      spdlog::error("Exception ticking a race scheduler: {}", x.what());
    }
  }
}

void RaceNetworkHandler::NotifySummonCharacter(
    data::Uid characterUid,
    bool force,
    std::string characterName,
    uint32_t roomUid,
    uint32_t ranchUid) noexcept
{
  protocol::AcCmdRCRequestUser notify{};
  notify.force = force;
  notify.characterName = characterName;
  notify.roomUid = roomUid;
  notify.ranchUid = ranchUid;

  try
  {
     const auto targetClientId = GetClientIdByCharacterUid(characterUid);
     _commandServer.QueueCommand<protocol::AcCmdRCRequestUser>(targetClientId, [notify](){ return notify; });
  }
  catch(const std::exception&)
  {
    // Dont care if the client is not found, we just won't send the notification
  }
}

void RaceNetworkHandler::NotifyRoomNameChanged(
  const uint32_t roomUid) noexcept
{
  _serverInstance.GetRoomSystem().GetRoom(
    roomUid,
    [this](const Room& room)
    {
      const protocol::AcCmdCRChangeRoomOptionsNotify notify{
        .optionsBitfield = protocol::RoomOptionType::Name,
        .name = room.GetRoomSnapshot().details.name};

      for (const auto& player : room.GetPlayers() | std::views::values)
      {
        try
        {
          _commandServer.QueueCommand<protocol::AcCmdCRChangeRoomOptionsNotify>(
            player.GetClientId(),
            [notify]()
            {
              return notify;
            });
        }
        catch (const std::exception&)
        {
          // the player disconnected
        }
      }
    });
}

void RaceNetworkHandler::SendRanchBonusNotify(
  const data::Uid characterUid,
  const uint32_t ranchProgress,
  const uint32_t carrotsGained)
{
  const auto clientId = FindClientIdByCharacterUid(characterUid);
  if (not clientId)
    return;

  const protocol::AcCmdCRUpdateRanchLevelNotify notify{
    .ranchProgress = ranchProgress,
    .carrotsGained = carrotsGained};

  _commandServer.QueueCommand<decltype(notify)>(
    *clientId,
    [notify]()
    {
      return notify;
    });
}

void RaceNetworkHandler::SendDailyQuestNotificationToCharacter(
  uint32_t characterUid,
  uint16_t questId,
  const protocol::ObjectiveProgress& objectiveProgress,
  uint32_t carrotsReward,
  protocol::QuestRewardType rewardType,
  uint32_t unk2,
  uint32_t mountExp)
{
  const protocol::AcCmdRCUpdateDailyQuestNotify updateNotify{
    .characterUid = characterUid,
    .questId = questId,
    .objectiveProgress = objectiveProgress,
    .carrotsReward = carrotsReward,
    .rewardType = rewardType,
    .unk2 = unk2,
    .mountExp = mountExp};

  try
  {
    const ClientId clientId = GetClientIdByCharacterUid(characterUid);
    _commandServer.QueueCommand<protocol::AcCmdRCUpdateDailyQuestNotify>(
      clientId,
      [updateNotify]()
      {
        return updateNotify;
      });
  }
  catch (const std::exception&)
  {
    // Ignore
  }
}

void RaceNetworkHandler::HandleClientConnected(ClientId clientId)
{
  {
    std::scoped_lock lock(_clientsMutex);
    _clients.try_emplace(clientId);
  }

  spdlog::debug(
    "Client {} connected to the race server from {}",
    clientId,
    _commandServer.GetClientAddress(clientId).to_string());
}

void RaceNetworkHandler::HandleClientDisconnected(ClientId clientId)
{
  const auto& clientContext = GetClientContext(clientId, false);
  if (clientContext.isAuthenticated)
  {
    std::unique_lock lock(_raceInstancesMutex);
    const auto raceIter = _raceInstances.find(clientContext.roomUid);
    if (raceIter != _raceInstances.cend())
    {
      lock.unlock();
      HandleLeaveRoom(clientId);
    }
  }

  // If client had a P2dId, erase it from client map and release it from the pool
  if (_p2dIds.contains(clientId))
  {
    // Erase client P2dId and release it
    const race::P2dId p2dId = _p2dIds.at(clientId);
    _p2dIds.erase(clientId);
    _p2dIdPool.Release(p2dId);
  }

  spdlog::info("Client {} disconnected from the race server", clientId);

  std::scoped_lock lock(_clientsMutex);
  _clients.erase(clientId);
}

void RaceNetworkHandler::DisconnectCharacter(data::Uid characterUid)
{
  try
  {
    _commandServer.DisconnectClient(GetClientIdByCharacterUid(characterUid));
  }
  catch (const std::exception&)
  {
    // We really don't care.
  }
}

size_t RaceNetworkHandler::GetRoomCount()
{
  std::scoped_lock lock(_raceInstancesMutex);
  return _raceInstances.size();
}

Config::Race& RaceNetworkHandler::GetConfig()
{
  return GetServerInstance().GetSettings().race;
}

ServerInstance& RaceNetworkHandler::GetServerInstance()
{
  return _serverInstance;
}

CommandServer& RaceNetworkHandler::GetCommandServer()
{
  return _commandServer;
}

uint16_t RaceNetworkHandler::GetOrCreateP2dId(ClientId clientId)
{
  const auto existingP2dIdIter = _p2dIds.find(clientId);
  if (existingP2dIdIter != _p2dIds.end())
    return existingP2dIdIter->second;

  const std::optional<race::P2dId> p2dId = _p2dIdPool.Acquire();
  if (not p2dId.has_value())
    throw std::runtime_error("P2dId pool has been exhausted.");

  _p2dIds.emplace(clientId, p2dId.value());
  return p2dId.value();
}

RaceNetworkHandler::ClientContext& RaceNetworkHandler::GetClientContext(ClientId clientId, bool requireAuthorized)
{
  auto clientContextIter = _clients.find(clientId);
  if (clientContextIter == _clients.end())
    throw std::runtime_error("Race client is not available");

  auto& clientContext = clientContextIter->second;
  if (requireAuthorized && not clientContext.isAuthenticated)
    throw std::runtime_error("Race client is not authenticated");

  return clientContext;
}

std::optional<ClientId> RaceNetworkHandler::FindClientIdByCharacterUid(data::Uid characterUid)
{
  for (auto& [clientId, clientContext] : _clients)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated)
      return clientId;
  }

  return std::nullopt;
}

ClientId RaceNetworkHandler::GetClientIdByCharacterUid(data::Uid characterUid)
{
  const auto clientId = FindClientIdByCharacterUid(characterUid);
  if (not clientId)
    throw std::runtime_error("Character not associated with any client");

  return *clientId;
}

void RaceNetworkHandler::ApplyMountEquipmentStats(
  tracker::RaceTracker::Racer& racer,
  const std::vector<data::Tid>& equippedTids)
{
  const auto& itemRegistry = GetServerInstance().GetItemRegistry();

  std::vector<uint32_t> validTids;
  for (const auto tid : equippedTids)
  {
    if (tid == data::InvalidTid)
      continue;

    // Only mount parts count towards mount stats and sets.
    const auto itemTemplate = itemRegistry.GetItem(tid);
    if (not itemTemplate.has_value()
      || not itemTemplate->mountPartInfo.has_value())
    {
      continue;
    }

    validTids.emplace_back(tid);

    if (itemTemplate->mountAbility.has_value())
    {
      const auto& ability = itemTemplate->mountAbility.value();
      racer.mountStats.agility += ability.agility;
      racer.mountStats.ambition += ability.ambition;
      racer.mountStats.rush += ability.rush;
      racer.mountStats.endurance += ability.endurance;
      racer.mountStats.courage += ability.courage;
    }
  }

  // A racer can only benefit from a single set bonus at a time, so the first
  // fully-equipped set wins.
  racer.activeSetEffect = registry::SetEquipEffect::None;
  const auto activeSets = itemRegistry.GetActiveSets(validTids);
  if (not activeSets.empty())
    racer.activeSetEffect = activeSets.front()->equipEffect;
}

void RaceNetworkHandler::RefreshBotsForDifficulty(
  RaceInstance& raceInstance,
  Room& room,
  const uint8_t difficulty)
{
  auto& tracker = raceInstance.GetTracker();

  // Remove existing bots.
  std::erase_if(
    tracker.GetRacers(),
    [this, &room](const auto& pair)
    {
      const auto& [botUid, racer] = pair;
      if (not racer.IsBot())
        return false;

      const protocol::AcCmdCRLeaveRoomNotify leaveNotify{
        .characterId = botUid};
      for (const auto& player : room.GetPlayers() | std::views::values)
      {
        _commandServer.QueueCommand<decltype(leaveNotify)>(
          player.GetClientId(),
          [leaveNotify]()
          {
            return leaveNotify;
          });
      }

      return true;
    });

  const auto& roomDetails = room.GetRoomDetails();

  // Validate gamemode.
  switch (roomDetails.gameMode)
  {
    case Room::GameMode::Speed:
    case Room::GameMode::Magic:
      break;
    default:
      return;
  }

  // Validate teammode.
  if (roomDetails.teamMode != Room::TeamMode::Single)
    return;

  raceInstance.PrepareBots(difficulty);

  for (const auto& [botUid, racer] : raceInstance.GetTracker().GetRacers())
  {
    if (not racer.IsBot())
      continue;

    const protocol::Racer aiRacerProto{
      .level = 1,
      .oid = racer.oid,
      .uid = botUid,
      .name = racer.botConfig->name,
      .teamColor = protocol::TeamColor::None,
      .isHidden = false,
      .isNPC = true,
      .npcTid = racer.botConfig->presetId};

    const protocol::AcCmdCREnterRoomNotify aiNotify{
      .racer = aiRacerProto,
      .averageTimeRecord = 0};

    for (const auto& player : room.GetPlayers() | std::views::values)
    {
      _commandServer.QueueCommand<decltype(aiNotify)>(
        player.GetClientId(),
        [aiNotify]()
        {
          return aiNotify;
        });
    }
  }
}

tracker::RaceTracker::Racer* RaceNetworkHandler::FindControlledRacer(
  RaceInstance& raceInstance,
  const ClientContext& clientContext,
  const tracker::Oid oid)
{
  auto& tracker = raceInstance.GetTracker();
  if (not tracker.HasRacerWithOid(oid))
    return nullptr;

  auto& racer = tracker.GetRacerByOid(oid);

  // A bot can only be acted for by the client simulating it.
  if (racer.IsBot())
  {
    return raceInstance.GetBotControllerUid() == clientContext.characterUid
      ? &racer
      : nullptr;
  }

  if (not tracker.IsRacer(clientContext.characterUid))
    return nullptr;

  return tracker.GetRacer(clientContext.characterUid).oid == oid
    ? &racer
    : nullptr;
}

std::optional<ClientId> RaceNetworkHandler::FindRacerClientId(
  RaceInstance& raceInstance,
  const data::Uid racerUid)
{
  // A bot's packets go to the client simulating it.
  if (raceInstance.GetTracker().IsRacer(racerUid)
    && raceInstance.GetTracker().GetRacer(racerUid).IsBot())
  {
    const auto controllerUid = raceInstance.GetBotControllerUid();
    if (controllerUid == data::InvalidUid)
      return std::nullopt;

    return FindClientIdByCharacterUid(controllerUid);
  }

  return FindClientIdByCharacterUid(racerUid);
}

RaceNetworkHandler::ClientContext& RaceNetworkHandler::GetClientContextByCharacterUid(
  const data::Uid characterUid)
{
  for (auto& clientContext : _clients | std::views::values)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated)
      return clientContext;
  }

  throw std::runtime_error("Character not associated with any client");
}

RaceInstance& RaceNetworkHandler::GetRaceInstance(
  const ClientContext& clientContext,
  const bool checkRacer)
{
  // Check if the client has an invalid room UID
  if (clientContext.roomUid == data::InvalidUid)
    throw std::runtime_error(
      std::format("Tried to get race instance for character '{}' but room uid is invalid",
        clientContext.characterUid));

  // Sanity check if a race instance by that room UID exists
  if (not _raceInstances.contains(clientContext.roomUid))
    throw std::runtime_error(
      std::format("Tried to get race instance for character '{}' but room '{}' does not exist",
        clientContext.characterUid,
        clientContext.roomUid));

  auto& raceInstance = _raceInstances.at(clientContext.roomUid);

  // If not racing cqommand then we are done here
  // HurdleClearResult, HandleSpur etc.
  if (not checkRacer)
    return raceInstance;

  // Check if the character is a racer
  // Protects against characters waiting in the waiting room but emitting racing commands
  if (not raceInstance.GetTracker().IsRacer(clientContext.characterUid))
    throw std::runtime_error(
      std::format("Tried to get race instance '{}' but character '{}' is not a racer",
        clientContext.roomUid,
        clientContext.characterUid));

  return raceInstance;
}

void RaceNetworkHandler::HandleEnterRoom(
  ClientId clientId,
  const protocol::AcCmdCREnterRoom& command)
{
  auto& clientContext = _clients[clientId];

  size_t identityHash = std::hash<uint32_t>()(command.characterUid);
  boost::hash_combine(identityHash, command.roomUid);

  clientContext.isAuthenticated = _serverInstance.GetOtpSystem().AuthorizeCode(
    identityHash,
    command.oneTimePassword);

  const bool doesRoomExist = _serverInstance.GetRoomSystem().RoomExists(
    command.roomUid);

  const bool isObserver = _serverInstance.GetRoomSystem().IsObserver(
    command.characterUid);

  // Observers do not race, so it does not matter whether they are able to.
  const bool canRace = isObserver || _serverInstance.GetHorseSystem().CanCharacterRace(
    command.characterUid);

  // Determine the racer count and whether the room is full.
  bool isOvercrowded = false;
  if (clientContext.isAuthenticated && canRace)
  {
    _serverInstance.GetRoomSystem().GetRoom(
      command.roomUid,
      [&isOvercrowded, clientId, characterUid = command.characterUid, isObserver](Room& room)
      {
        // If the player is not able to be added, the room is full.
        isOvercrowded = not room.AddPlayer(
          clientId,
          characterUid,
          isObserver && room.AllowsObservers());
      });
  }

  // Cancel the enter room if the client is not authenticated,
  // the room does not exist, the horse is exhausted or unmounted, or the room is full.
  if (not clientContext.isAuthenticated
    || not doesRoomExist
    || not canRace
    || isOvercrowded)
  {
    if (clientContext.isAuthenticated && not canRace)
    {
      spdlog::warn(
        "Character '{}' attempted to enter room '{}' with an exhausted or invalid mount; denying entry and returning to ranch",
        command.characterUid,
        command.roomUid);
    }

    const protocol::AcCmdCREnterRoomCancel response{};
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  // The client is authorized so we can trust the identifiers
  // that were provided.
  clientContext.characterUid = command.characterUid;
  clientContext.roomUid = command.roomUid;
  clientContext.userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;

  std::scoped_lock lock(_raceInstancesMutex);
  // Try to emplace the room instance.
  const auto& [raceInstanceIter, inserted] = _raceInstances.try_emplace(
    command.roomUid,
    *this,
    command.roomUid);

  auto& raceInstance = raceInstanceIter->second;

  // If the room instance was just created, set it up.
  if (inserted)
  {
    raceInstance.GetRoom([masterUid = command.characterUid](Room& room)
    {
      auto& roomDetails = room.GetRoomDetails();
      roomDetails.masterUid = masterUid;
    });
  }

  _serverInstance.GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [inserted, clientContext](const data::Character& character)
    {
      if (inserted)
        spdlog::info("Player {} ({}) has created [Room {}]",
          clientContext.userName,
          character.name(),
          clientContext.roomUid);
      else
        spdlog::info("Player {} ({}) has joined [Room {}]",
          clientContext.userName,
          character.name(),
          clientContext.roomUid);
    });

  // Todo: Roll the code for the connecting client.
  // Todo: The response contains the code, somewhere.
  _commandServer.SetCode(clientId, {});

  protocol::AcCmdCREnterRoomOK response{
    .isRoomWaiting = raceInstance.GetStage() == RaceInstance::Stage::Waiting,
    .uid = command.roomUid};

  // If race instance exists and race is not waiting then
  // set the elapsed time since loading started
  if (not inserted and raceInstance.GetStage() != RaceInstance::Stage::Waiting)
  {
    response.elapsedTime = static_cast<uint32_t>(
      std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - raceInstance.GetLoadingStartTimePoint()).count());
  }

  try
  {
    _serverInstance.GetRoomSystem().GetRoom(
      command.roomUid,
      [&response](Room& room)
      {
        const auto& roomDetails = room.GetRoomDetails();
        response.roomDescription = {
          .name = roomDetails.name,
          .maxPlayerCount = static_cast<uint8_t>(roomDetails.maxPlayerCount),
          .password = roomDetails.password,
          .gameModeMaps = static_cast<uint8_t>(roomDetails.gameMode),
          .gameMode = static_cast<protocol::GameMode>(roomDetails.gameMode),
          .mapBlockId = roomDetails.courseId,
          .teamMode = static_cast<protocol::TeamMode>(roomDetails.teamMode),
          .missionId = roomDetails.missionId,
          .unk6 = roomDetails.npcDifficulty,
          .skillBracket = roomDetails.skillBracket};

        const auto& winStreak = room.GetWinStreak();
        if (roomDetails.teamMode == Room::TeamMode::Team)
        {
          response.teamWinStreak.teamColor =
            winStreak.team == Room::Player::Team::Red ? protocol::TeamColor::Red
            : winStreak.team == Room::Player::Team::Blue ? protocol::TeamColor::Blue
            : protocol::TeamColor::None;
          response.teamWinStreak.winStreakCount = winStreak.teamWins;

          if (winStreak.teamWins > 0)
          {
            for (const auto& [characterUid, player] : room.GetPlayers())
            {
              if (player.GetTeam() == winStreak.team)
                response.teamWinStreak.characterUids.emplace_back(characterUid);
            }
          }
        }
        else
        {
          response.ffaWinStreak.characterUid = winStreak.characterUid;
          response.ffaWinStreak.winStreakCount = winStreak.characterWins;
        }
      });
  }
  catch (const std::exception&)
  {
    throw std::runtime_error("Client tried entering a deleted room");
  }

  protocol::Racer joiningRacer;

  // Collect the room players.
  std::vector<data::Uid> characterUids;
  data::Uid roomMasterUid{data::InvalidUid};
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&characterUids, &roomMasterUid](Room& room)
    {
      roomMasterUid = room.GetRoomDetails().masterUid;
      for (const auto& characterUid : room.GetPlayers() | std::views::keys)
      {
        characterUids.emplace_back(characterUid);
      }
    });

  // Build the room players.
  for (const auto& characterUid : characterUids)
  {
    auto& protocolRacer = response.racers.emplace_back();
    protocolRacer.isMaster = characterUid == roomMasterUid;

    bool isPlayerReady = false;
    bool isPlayerObserver = false;
    Room::Player::Team team;

    _serverInstance.GetRoomSystem().GetRoom(
      clientContext.roomUid,
      [&isPlayerReady, &isPlayerObserver, &team, characterUid](Room& room)
      {
        const auto& player = room.GetPlayer(characterUid);
        isPlayerObserver = player.IsObserver();
        isPlayerReady = player.IsReady();
        team = player.GetTeam();
      });

    // Fill data from the character record.
    const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
      characterUid);
    characterRecord.Immutable(
      [this, isPlayerReady, isPlayerObserver, team, &protocolRacer](
        const data::Character& character)
      {
        const auto& settingsRecord = GetServerInstance().GetDataDirector().GetSettings(character.settingsUid());
        if (settingsRecord.IsAvailable())
        {
          settingsRecord.Immutable(
            [&protocolRacer, modelId = character.parts.modelId()](const data::Settings& settings)
            {
              if (not settings.hideAge())
              {
                // TODO: Add age here (find if it is even possible)
                // todo: model constants
                protocolRacer.gender =
                  modelId == 10 ? protocol::Gender::Boy :
                  modelId == 20 ? protocol::Gender::Girl :
                  throw std::runtime_error("Character gender not recognised by model ID");
              }
            });
        }
        else
        {
          spdlog::warn("Settings record for character {} was not found, skipping role/gender assignment...",
            character.uid());
        }

        protocolRacer.level = character.level();
        protocolRacer.uid = character.uid();
        protocolRacer.name = character.name();
        protocolRacer.role = static_cast<protocol::Racer::Role>(character.role());
        protocolRacer.isHidden = isPlayerObserver;
        protocolRacer.isNPC = false;
        protocolRacer.isReady = isPlayerReady;

        switch (team)
        {
          case Room::Player::Team::Red:
            protocolRacer.teamColor = protocol::TeamColor::Red;
            break;
          case Room::Player::Team::Blue:
            protocolRacer.teamColor = protocol::TeamColor::Blue;
            break;
          default:
            protocolRacer.teamColor = protocol::TeamColor::None;
            break;
        }

        protocolRacer.avatar = protocol::Avatar{};

        protocol::BuildProtocolCharacter(
          protocolRacer.avatar->character, character);

        // Build the character equipment.
        protocol::BuildProtocolItems(
          protocolRacer.avatar->equipment,
          *_serverInstance.GetDataDirector().GetItemCache().Get(
            character.characterEquipment()));

        const auto mountRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
          character.mountUid());
        mountRecord->Immutable(
          [&protocolRacer](const data::Horse& mount)
          {
            protocol::BuildProtocolHorse(protocolRacer.avatar->mount, mount);
          });

        if (character.guildUid() != data::InvalidUid)
        {
          GetServerInstance().GetDataDirector().GetGuild(character.guildUid()).Immutable(
            [&protocolRacer, characterUid = character.uid()](const data::Guild& guild)
            {
              protocol::BuildProtocolGuild(protocolRacer.guild, guild);

              if (guild.owner() == characterUid)
              {
                protocolRacer.guild.guildRole = protocol::GuildRole::Owner;
              }
              else if (std::ranges::contains(guild.officers(), characterUid))
              {
                protocolRacer.guild.guildRole = protocol::GuildRole::Officer;
              }
              else
              {
                protocolRacer.guild.guildRole = protocol::GuildRole::Member;
              }
            });
        }

        if (character.petUid() != data::InvalidUid)
        {
          const auto& petRecord = GetServerInstance().GetDataDirector().GetPet(character.petUid());
          if (petRecord.IsAvailable())
          {
            petRecord.Immutable(
              [&protocolRacer](const data::Pet& pet)
              {
                protocol::BuildProtocolPet(protocolRacer.pet, pet);
              });
          }
          else
          {
            spdlog::warn("Character {} tried to load pet {} but it is not available.",
              character.uid(),
              character.petUid());
          }
        }
      });

    if (characterUid == clientContext.characterUid)
    {
      joiningRacer = protocolRacer;
    }
  }

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  const protocol::AcCmdCREnterRoomNotify notify{
    .racer = joiningRacer,
    .averageTimeRecord = clientContext.characterUid};

  // Player should be added to the room at this point,
  // broadcast to room except joining player
  this->BroadcastExceptCharacterUid(
    raceInstance,
    notify,
    clientContext.characterUid);
}

void RaceNetworkHandler::HandleChangeRoomOptions(
  const ClientId clientId,
  const protocol::AcCmdCRChangeRoomOptions& command)
{
  // todo: validate command fields
  const auto& clientContext = GetClientContext(clientId);

  if (command.optionsBitfield == protocol::RoomOptionType::None)
    // If no options have been changed then do not broadcast notify
    // This prevents a bug with the race elapsed time from occurring
    return;

  const std::bitset<6> options(
    static_cast<uint16_t>(command.optionsBitfield));

  if (options.test(0))
  {
    _serverInstance.GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
      [&command, clientContext](const data::Character& character)
      {
        spdlog::info("Room {}'s name changed by '{}' ('{}') to '{}'",
          clientContext.roomUid,
          clientContext.userName,
          character.name(),
          command.name);
      });
  }

  // Change the room options.
  Room::Details updatedRoomDetails{};
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [this, &options, &command, &updatedRoomDetails, &clientContext](Room& room)
    {
      auto& roomDetails = room.GetRoomDetails();

      if (options.test(0))
      {
        // Client moderates itself but enforce it server-side too.
        // Moderate the room name if it is being changed.
        if (_serverInstance.GetModerationSystem().Moderate(command.name).isPrevented)
        {
          spdlog::warn("Room {}'s name change by '{}' was prevented by moderation: '{}'",
            room.GetUid(),
            clientContext.userName,
            command.name);
        }
        else
        {
          // Moderation passed, set name
          roomDetails.name = command.name;
        }
      }
      if (options.test(1))
      {
        roomDetails.maxPlayerCount = command.playerCount;
      }
      if (options.test(2))
      {
        roomDetails.password = command.password;
      }
      if (options.test(3))
      {
        switch (command.gameMode)
        {
          case protocol::GameMode::Speed:
            roomDetails.gameMode = Room::GameMode::Speed;
            break;
          case protocol::GameMode::Magic:
            roomDetails.gameMode = Room::GameMode::Magic;
            break;
          case protocol::GameMode::Mission:
            roomDetails.gameMode = Room::GameMode::Mission;
            break;
          default:
            spdlog::error("Unknown game mode '{}'", static_cast<uint32_t>(command.gameMode));
        }
      }
      if (options.test(4))
      {
        roomDetails.courseId = command.mapBlockId;
      }
      if (options.test(5))
      {
        // AI level 0 is a solo time trial, 1 to 4 add bots.
        static constexpr uint8_t MaxDifficulty = 4;
        roomDetails.npcDifficulty = std::min(
          command.npcDifficulty,
          MaxDifficulty);
      }
      updatedRoomDetails = roomDetails;
    });

  if (options.test(5))
  {
    // Lock the race instances before the room, like everywhere else.
    std::scoped_lock lock(_raceInstancesMutex);
    auto& raceInstance = GetRaceInstance(clientContext, false);

    // Only refresh the line-up while the room is waiting, never mid-race.
    if (raceInstance.GetStage() == RaceInstance::Stage::Waiting)
    {
      _serverInstance.GetRoomSystem().GetRoom(
        clientContext.roomUid,
        [this, &raceInstance](Room& room)
        {
          RefreshBotsForDifficulty(
            raceInstance,
            room,
            room.GetRoomDetails().npcDifficulty);
        });
    }
  }

  const protocol::AcCmdCRChangeRoomOptionsNotify notify{
    .optionsBitfield = command.optionsBitfield,
    .name = updatedRoomDetails.name,
    .playerCount = static_cast<uint8_t>(updatedRoomDetails.maxPlayerCount),
    .password = updatedRoomDetails.password,
    .gameMode = static_cast<protocol::GameMode>(updatedRoomDetails.gameMode),
    .mapBlockId = updatedRoomDetails.courseId,
    .npcDifficulty = updatedRoomDetails.npcDifficulty};

  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [this, &notify](const Room& room)
    {
      for (const auto& player : room.GetPlayers() | std::views::values)
      {
        try
        {
          _commandServer.QueueCommand<protocol::AcCmdCRChangeRoomOptionsNotify>(
            player.GetClientId(),
            [notify]()
            {
              return notify;
            });
        }
        catch (const std::exception&)
        {
          // the player disconnected
        }
      }
    });
}

void RaceNetworkHandler::HandleChangeTeam(
  const ClientId clientId,
  const protocol::AcCmdCRChangeTeam& command)
{
  const auto& clientContext = GetClientContext(clientId);

  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&command](Room& room)
    {
      auto& player = room.GetPlayer(command.characterOid);
      // Observers are not a part of any team.
      if (player.IsObserver())
        return;

      switch (command.teamColor)
      {
        case protocol::TeamColor::Red:
          player.SetTeam(Room::Player::Team::Red);
          break;
        case protocol::TeamColor::Blue:
          player.SetTeam(Room::Player::Team::Blue);
          break;
        default: {}
      }
    });

  std::scoped_lock lock(_raceInstancesMutex);
  const auto& raceInstance = GetRaceInstance(clientContext, false);

  if (raceInstance.GetStage() != RaceInstance::Stage::Waiting)
  {
    // A racer tried to change teams when not in the waiting room
    // No response needed, client does not change until it receives an OK
    return;
  }

  const protocol::AcCmdCRChangeTeamOK response{
    .characterOid = command.characterOid,
    .teamColor = command.teamColor};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  // Notify all other clients in the room
  const protocol::AcCmdCRChangeTeamNotify notify{
    .characterOid = command.characterOid,
    .teamColor = command.teamColor};
  this->BroadcastExceptCharacterUid(
    raceInstance,
    notify,
    clientContext.characterUid);
}

void RaceNetworkHandler::HandleLeaveRoom(ClientId clientId)
{
  protocol::AcCmdCRLeaveRoomOK response{};

  auto& clientContext = GetClientContext(clientId);
  if (clientContext.roomUid == 0)
    return;

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext, false);

  _serverInstance.GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [clientContext](const data::Character& character)
    {
      spdlog::info("Player {} ({}) has left [Room {}]",
        clientContext.userName,
        character.name(),
        clientContext.roomUid);
    });

  if (raceInstance.GetTracker().IsRacer(clientContext.characterUid))
  {
    auto& racer = raceInstance.GetTracker().GetRacer(clientContext.characterUid);
    racer.state = tracker::RaceTracker::Racer::State::Disconnected;

    // Notify all the other racers that the client has disconnected
    const protocol::AcCmdUserRaceDeleteNotify deleteNotify{
      .racerOid = racer.oid};
    this->BroadcastExceptCharacterUid(
      raceInstance,
      deleteNotify,
      clientContext.characterUid);

    // Nobody else simulates the bots, so they leave the race with their controller.
    // Otherwise they would never finish and the race would never end.
    if (raceInstance.GetBotControllerUid() == clientContext.characterUid
      && raceInstance.GetStage() != RaceInstance::Stage::Waiting)
    {
      for (auto& botRacer : raceInstance.GetTracker().GetRacers() | std::views::values)
      {
        if (not botRacer.IsBot()
          || botRacer.state == tracker::RaceTracker::Racer::State::Disconnected)
        {
          continue;
        }

        botRacer.state = tracker::RaceTracker::Racer::State::Disconnected;

        const protocol::AcCmdUserRaceDeleteNotify botDeleteNotify{
          .racerOid = botRacer.oid};
        this->BroadcastExceptCharacterUid(
          raceInstance,
          botDeleteNotify,
          clientContext.characterUid);
      }
    }
  }

  raceInstance.RemoveObserver(clientContext.characterUid);

  data::Uid roomMasterUid{data::InvalidUid};
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&roomMasterUid, characterUid = clientContext.characterUid](Room& room)
    {
      roomMasterUid = room.GetRoomDetails().masterUid;
      room.RemovePlayer(characterUid);
    });

  // Check if the leaving player was the leader
  const bool wasMaster = roomMasterUid == clientContext.characterUid;

  {
    // Notify other clients in the room about the character leaving.
    const protocol::AcCmdCRLeaveRoomNotify notify{
      .characterId = clientContext.characterUid,
      .unk0 = 1};
    // No need to prevent self broadcast, player should be
    // removed from the room
    this->Broadcast(raceInstance, notify);
  }

  if (wasMaster)
  {
    std::vector<data::Uid> candidates;

    // If the race room is waiting pick from room users,
    // otherwise we have to pick a player from the race.
    // This prevents the new leader from being able to start
    // next race and cause confusion.
    if (raceInstance.GetStage() == RaceInstance::Stage::Waiting)
    {
      _serverInstance.GetRoomSystem().GetRoom(
        clientContext.roomUid,
        [&candidates](const Room& room)
        {
          for (const auto& [characterUid, player] : room.GetPlayers())
          {
            if (not player.IsObserver())
              candidates.emplace_back(characterUid);
          }

          // Only leave the room to an observer when there is nobody else.
          if (candidates.empty())
          {
            std::ranges::copy(
              room.GetPlayers() | std::views::keys,
              std::back_inserter(candidates));
          }
        });
    }
    else
    {
      // Get active racers (that are still connected)
      auto& tracker = raceInstance.GetTracker();
      std::ranges::copy_if(
        tracker.GetRacers() | std::views::keys,
        std::back_inserter(candidates),
        [&tracker](const data::Uid characterUid)
        {
          const auto& racer = tracker.GetRacer(characterUid);
          // Bots can not become the room master.
          return not racer.IsBot()
            && racer.state != tracker::RaceTracker::Racer::State::Disconnected;
        });
    }

    // Pick a candidate
    // For now, we pick the first racer
    // todo: sort by performance
    if (not candidates.empty())
    {
      const data::Uid candidateUid = candidates.front();
      const auto& newMasterClientContext = GetClientContextByCharacterUid(candidateUid);

      std::string newMasterCharacterName;
      _serverInstance.GetDataDirector().GetCharacter(newMasterClientContext.characterUid).Immutable(
        [&newMasterCharacterName](const data::Character& character)
        {
          newMasterCharacterName = character.name();
        });

      spdlog::info("Player {} ({}) became the master of [Room {}] after the previous master left",
        newMasterClientContext.userName,
        newMasterCharacterName,
        clientContext.roomUid);

      // Update the room details to make the new master official
      _serverInstance.GetRoomSystem().GetRoom(
        clientContext.roomUid,
        [masterUid = newMasterClientContext.characterUid](Room& room)
        {
          room.GetRoomDetails().masterUid = masterUid;
        });

      // Notify other clients in the room about the new master.
      const protocol::AcCmdCRChangeMasterNotify notify{
        .masterUid = newMasterClientContext.characterUid};
      this->Broadcast(raceInstance, notify);
    }
  }

  {
    // Delete room if empty
    bool roomEmpty{false};
    raceInstance.GetRoom(
      [this, &roomEmpty](const Room& room)
      {
        if (not room.IsEmpty())
          // Room is not empty
          return;

        roomEmpty = true;
      });

    if (roomEmpty)
    {
      _serverInstance.GetRoomSystem().DeleteRoom(clientContext.roomUid);
      _raceInstances.erase(clientContext.roomUid);
    }
  }

  clientContext.roomUid = data::InvalidUid;

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RaceNetworkHandler::HandleReadyRace(
  const ClientId clientId,
  const protocol::AcCmdCRReadyRace&)
{
  const auto& clientContext = GetClientContext(clientId);

  bool isPlayerReady = false;
  bool isObserver = false;
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&isPlayerReady, &isObserver, characterUid = clientContext.characterUid](Room& room)
    {
      auto& player = room.GetPlayer(characterUid);
      isObserver = player.IsObserver();
      if (not isObserver)
        isPlayerReady = player.ToggleReady();
    });

  // Nobody waits for observers, the other clients do not even show them.
  if (isObserver)
    return;

  const protocol::AcCmdCRReadyRaceNotify notify{
    .characterUid = clientContext.characterUid,
    .isReady = isPlayerReady};

  std::scoped_lock lock(_raceInstancesMutex);
  const auto& raceInstance = GetRaceInstance(clientContext, false);
  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleStartRace(
  const ClientId clientId,
  [[maybe_unused]] const protocol::AcCmdCRStartRace& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext, false);

  // Check if all race requirements are met to start the race
  data::Uid roomMasterUid{data::InvalidUid};
  Room::PreventStartReason preventStartReason{};
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&preventStartReason, &roomMasterUid, invokerCharacterUid = clientContext.characterUid](Room& room)
    {
      roomMasterUid = room.GetRoomDetails().masterUid;
      if (invokerCharacterUid != roomMasterUid)
        throw std::runtime_error("Client tried to start the race even though they're not the master");

      preventStartReason = room.CanRoomStart();
    });

  // Check if there is a reason why race cannot start
  switch (preventStartReason)
  {
    case Room::PreventStartReason::None:
      // No reason to prevent race start, continue
      break;
    case Room::PreventStartReason::NotAllPlayersReady:
      SendStartRaceCancel(clientId, protocol::AcCmdCRStartRaceCancel::Reason::NotReady);
      return;
    case Room::PreventStartReason::TeamImbalance:
      SendStartRaceCancel(clientId, protocol::AcCmdCRStartRaceCancel::Reason::NotTeamBalance);
      return;
    default:
      throw std::runtime_error("Prevent start reason not implemented");
  }

  const auto roomUid = clientContext.roomUid;

  RaceInstance::Parameters parameters;
  _serverInstance.GetRoomSystem().GetRoom(
    roomUid,
    [&parameters](Room& room)
    {
      auto& details = room.GetRoomDetails();

      parameters.gameMode = static_cast<protocol::GameMode>(details.gameMode);
      parameters.teamMode = static_cast<protocol::TeamMode>(details.teamMode);
      parameters.missionId = details.missionId;
      parameters.mapBlockId = details.courseId;
    });

  parameters.masterUid = roomMasterUid;

  // Clear the tracker before the race.
  raceInstance.GetTracker().Clear();

  if (not raceInstance.Start(parameters))
  {
    SendStartRaceCancel(clientId, protocol::AcCmdCRStartRaceCancel::Reason::Generic);
    return;
  }

  uint32_t raceCountdownMs{0};
  if (parameters.gameMode != protocol::GameMode::Mission)
  {
    constexpr uint32_t GameCountdownKey = 17;
    constexpr uint32_t DefaultCountdownMs = 5310;

    const auto& countdown = GetServerInstance()
      .GetSystemContentRegistry()
      .GetValue(GameCountdownKey);

    protocol::AcCmdRCRoomCountdown roomCountdown{
      .countdown = countdown.has_value()
        ? countdown.value()
        : DefaultCountdownMs,
      .mapBlockId = static_cast<uint16_t>(raceInstance.GetMapBlockId())};

    // Start with bonus course set to none by default
    raceInstance.SetBonusCourseType(protocol::BonusCourseType::None);

    // Randomly assign a bonus course if the room has 8 players
    {
      constexpr size_t RequiredPlayerCount = 8;
      bool hasRequiredPlayerCount = false;
      _serverInstance.GetRoomSystem().GetRoom(
        roomUid,
        [&hasRequiredPlayerCount](const Room& room)
        {
          hasRequiredPlayerCount = room.GetPlayerCount() == RequiredPlayerCount;
        });

      if (hasRequiredPlayerCount)
      {
        auto& gen = server::util::GetRandomEngine();
        std::uniform_int_distribution<uint32_t> chanceDist(1, 100);

        constexpr uint32_t BonusCourseChance = 50;
        const bool isBonusCourse = chanceDist(gen) <= BonusCourseChance;
        if (isBonusCourse)
        {
          std::uniform_int_distribution<uint32_t> typeDist(1, 3);
          const auto selectedType = static_cast<protocol::BonusCourseType>(typeDist(gen));
          roomCountdown.bonusCourseType = selectedType;
          raceInstance.SetBonusCourseType(selectedType);
        }
      }
    }

    raceCountdownMs = roomCountdown.countdown;

    // Broadcast room countdown.
    this->Broadcast(raceInstance, roomCountdown);
  }

  // Add the racers.
  _serverInstance.GetRoomSystem().GetRoom(
    roomUid,
    [&raceInstance](Room& room)
    {
      std::unordered_set<data::Uid> observers;
      for (const auto& [characterUid, roomPlayer] : room.GetPlayers())
      {
        if (roomPlayer.IsObserver())
          observers.emplace(characterUid);
      }

      raceInstance.SetObservers(observers);

      for (const auto& [characterUid, roomPlayer] : room.GetPlayers())
      {
        // Observers are not a part of the race, they only watch it.
        if (roomPlayer.IsObserver())
          continue;

        auto& racer = raceInstance.GetTracker().AddRacer(characterUid);
        racer.state = tracker::RaceTracker::Racer::State::Loading;
        switch (roomPlayer.GetTeam())
        {
          case Room::Player::Team::Solo:
            racer.team = tracker::RaceTracker::Racer::Team::Solo;
            break;
          case Room::Player::Team::Red:
            racer.team = tracker::RaceTracker::Racer::Team::Red;
            break;
          case Room::Player::Team::Blue:
            racer.team = tracker::RaceTracker::Racer::Team::Blue;
            break;
        }
      }

      const auto& details = room.GetRoomDetails();
      switch (details.teamMode)
      {
        // Spawn bots for single player races
        case Room::TeamMode::Single:
        {
          switch (details.gameMode)
          {
            case Room::GameMode::Speed:
            case Room::GameMode::Magic:
            {
              raceInstance.PrepareBots(details.npcDifficulty);
              break;
            }
            default:
              break;
          }
          break;
        }
        default:
          break;
      }
    });

  _serverInstance.GetRoomSystem().GetRoom(
    roomUid,
    [](Room& room)
    {
      room.SetRoomPlaying(true);
    });

  // Queue race start after room countdown.
  _scheduler.Queue(
    [this, roomUid]()
    {
      std::scoped_lock raceInstanceLock(_raceInstancesMutex);

      const auto raceInstanceIter = _raceInstances.find(roomUid);;
      if (raceInstanceIter == _raceInstances.cend())
        return;

      auto& raceInstance = raceInstanceIter->second;
      const auto& parameters = raceInstance.GetParameters();

      const auto& lobbyConfig = GetServerInstance().GetLobbyDirector().GetConfig();
      protocol::AcCmdCRStartRaceNotify notify{
        .raceGameMode = parameters.gameMode,
        .raceTeamMode = parameters.teamMode,
        .raceMapBlockId = static_cast<uint16_t>(raceInstance.GetMapBlockId()),
        .p2pRelayAddress = lobbyConfig.advertisement.udpRaceRelay.address.to_uint(),
        .p2pRelayPort = lobbyConfig.advertisement.udpRaceRelay.port,
        .raceMissionId = parameters.missionId,};

      // Find the human racer's OID to assign as controller/simulator for AI racers
      tracker::Oid humanRacerOid = 0;
      const auto botControllerUid = raceInstance.GetBotControllerUid();
      if (botControllerUid != data::InvalidUid)
        humanRacerOid = raceInstance.GetTracker().GetRacer(botControllerUid).oid;

      // Build the racers.
      for (const auto& [characterUid, racer] : raceInstance.GetTracker().GetRacers())
      {
        if (racer.state == tracker::RaceTracker::Racer::State::Disconnected)
          continue;

        auto& protocolRacer = notify.racers.emplace_back(
          protocol::AcCmdCRStartRaceNotify::Player{
            .oid = racer.oid});

        if (racer.IsBot())
        {
          protocolRacer.name = racer.botConfig->name;
          protocolRacer.controllerOid = humanRacerOid;
          protocolRacer.aiRiderId = racer.botConfig->presetId;
        }
        else
        {
          protocolRacer.controllerOid = 0;
          GetServerInstance().GetDataDirector().GetCharacter(characterUid).Immutable(
            [&protocolRacer](const data::Character& character)
            {
              protocolRacer.name = character.name();
            });

          const ClientId racerClientId = GetClientIdByCharacterUid(characterUid);
          protocolRacer.p2dId = GetOrCreateP2dId(racerClientId);
        }

        switch (racer.team)
        {
          case tracker::RaceTracker::Racer::Team::Solo:
            protocolRacer.teamColor = protocol::TeamColor::None;
            break;
          case tracker::RaceTracker::Racer::Team::Red:
            protocolRacer.teamColor = protocol::TeamColor::Red;
            break;
          case tracker::RaceTracker::Racer::Team::Blue:
            protocolRacer.teamColor = protocol::TeamColor::Blue;
            break;
        }
      }

      // The observers have to be listed too. The clients know that they are observers
      // from the room, they only connect to them and do not create a racer.
      // Without its own entry an observer never opens its P2P sockets and crashes.
      for (const auto& [characterUid, oid] : raceInstance.GetObservers())
      {
        const auto observerClientId = FindClientIdByCharacterUid(characterUid);
        if (not observerClientId)
          continue;

        auto& protocolObserver = notify.racers.emplace_back(
          protocol::AcCmdCRStartRaceNotify::Player{
            .oid = oid,
            .p2dId = GetOrCreateP2dId(*observerClientId),
            .teamColor = protocol::TeamColor::None});

        GetServerInstance().GetDataDirector().GetCharacter(characterUid).Immutable(
          [&protocolObserver](const data::Character& character)
          {
            protocolObserver.name = character.name();
          });
      }

      const uint32_t raceWeatherType = GetRaceWeatherType(
        GetServerInstance().GetSystemContentRegistry(),
        GetServerInstance().GetWeatherRegistry());

      notify.isHorseInjuryEnabled = IsHorseInjuryEnabled(notify.raceGameMode);

      const bool isEligibleForSkills = (notify.raceGameMode == protocol::GameMode::Speed
        || notify.raceGameMode == protocol::GameMode::Magic)
        && notify.raceTeamMode == protocol::TeamMode::FFA;

      // Send to all clients participating in the race.
      raceInstance.GetRoom(
        [this, &raceInstance, &notify, isEligibleForSkills, raceWeatherType](const Room& room)
        {
          // Skills of the racers, collected for the observers.
          std::vector<protocol::AcCmdCRStartRaceNotify::RacerSkills> racerSkills;

          for (const auto& [characterUid, player] : room.GetPlayers())
          {
            if (not raceInstance.GetTracker().IsRacer(characterUid))
              continue;

            auto& racer = raceInstance.GetTracker().GetRacer(characterUid);
            notify.hostOid = racer.oid;

            bool weatherEnabled = true;
            data::Uid settingsUid = data::InvalidUid;
            const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
              characterUid);
            if (characterRecord.IsAvailable())
            {
              characterRecord.Immutable(
                [&settingsUid](const data::Character& character)
                {
                  settingsUid = character.settingsUid();
                });
            }
            const auto settingsRecord = GetServerInstance().GetDataDirector().GetSettings(
              settingsUid);
            if (settingsRecord.IsAvailable())
            {
              settingsRecord.Immutable(
                [&weatherEnabled](const data::Settings& settings)
                {
                  weatherEnabled = settings.weatherEnabled();
                });
            }
            notify.weatherType = weatherEnabled ? raceWeatherType : 0;

            // Skills only apply for speed single or magic single
            if (isEligibleForSkills)
            {
              // Notify racer of confirmed selection of skills
              GetServerInstance().GetDataDirector().GetCharacter(characterUid).Immutable(
                [&notify](const data::Character& character)
                {
                  // Get skill set by gamemode
                  const auto& skillSets =
                    notify.raceGameMode == protocol::GameMode::Speed ? character.skills.speed() :
                    notify.raceGameMode == protocol::GameMode::Magic ? character.skills.magic() :
                      throw std::runtime_error("Unknown game mode");

                  // Get racer's active skill set ID and set it in notify
                  notify.racerActiveSkillSet.setId = static_cast<uint8_t>(skillSets.activeSetId);

                  const auto& skillSet =
                    skillSets.activeSetId == 0 ? skillSets.set1 :
                    skillSets.activeSetId == 1 ? skillSets.set2 :
                    throw std::runtime_error("Invalid skill set ID");

                  // Slot 1, slot 2, bonus (calculated after)
                  notify.racerActiveSkillSet.skills[0] = skillSet.slot1;
                  notify.racerActiveSkillSet.skills[1] = skillSet.slot2;
                });

              // Bonus skills are unique for each racer in the racer
              // TODO: put these in a skill registry table
              std::vector<uint32_t> speedOnlyBonusSkills = {59, 32, 31};
              std::vector<uint32_t> magicOnlyBonusSkills = {34, 35, 36, 57, 58};
              std::vector<uint32_t> bonusSkillIds = {43, 29, 30}; // Speed + magic

              // Append to list depending on gamemode
              if (notify.raceGameMode == protocol::GameMode::Speed)
              {
                bonusSkillIds.insert(
                  bonusSkillIds.end(),
                  speedOnlyBonusSkills.begin(),
                  speedOnlyBonusSkills.end());
              }
              else if (notify.raceGameMode == protocol::GameMode::Magic)
              {
                bonusSkillIds.insert(
                  bonusSkillIds.end(),
                  magicOnlyBonusSkills.begin(),
                  magicOnlyBonusSkills.end());
              }

              std::uniform_int_distribution<uint32_t> bonusSkillDist(
                0,
                static_cast<uint32_t>(bonusSkillIds.size()) - 1);

              const auto bonusSkillIdx = bonusSkillDist(server::util::GetRandomEngine());
              notify.racerActiveSkillSet.skills[2] = bonusSkillIds[bonusSkillIdx];

              const auto& skills = notify.racerActiveSkillSet.skills;
              racerSkills.emplace_back(protocol::AcCmdCRStartRaceNotify::RacerSkills{
                .oid = racer.oid,
                .skills = {skills.begin(), skills.end()}});
            }

            _commandServer.QueueCommand<decltype(notify)>(
              player.GetClientId(),
              [notify]()
              {
                return notify;
              });
          }

          if (raceInstance.GetObservers().empty())
            return;

          // Observers get the same race, along with the skills of the racers.
          auto observerNotify = notify;
          observerNotify.weatherType = raceWeatherType;
          observerNotify.racerActiveSkillSet = {};
          observerNotify.hasRacerSkills = true;
          observerNotify.racerSkills = std::move(racerSkills);

          for (const auto& [characterUid, player] : room.GetPlayers())
          {
            const auto observerIter = raceInstance.GetObservers().find(characterUid);
            if (observerIter == raceInstance.GetObservers().cend())
              continue;

            observerNotify.hostOid = observerIter->second;

            _commandServer.QueueCommand<decltype(observerNotify)>(
              player.GetClientId(),
              [observerNotify]()
              {
                return observerNotify;
              });
          }
        });
    },
    Scheduler::Clock::now() + std::chrono::milliseconds(raceCountdownMs));
}

void RaceNetworkHandler::SendStartRaceCancel(
  ClientId clientId,
  protocol::AcCmdCRStartRaceCancel::Reason reason)
{
  _commandServer.QueueCommand<protocol::AcCmdCRStartRaceCancel>(
    clientId,
    [reason]()
    {
      return protocol::AcCmdCRStartRaceCancel{
        .reason = reason};
    });
}

void RaceNetworkHandler::HandleRaceTimer(
  ClientId clientId,
  const protocol::AcCmdUserRaceTimer& command)
{
  const auto& clientContext = GetClientContext(clientId);

  uint64_t serverRaceClock = 0;
  {
    std::scoped_lock lock(_raceInstancesMutex);
    const auto raceInstanceIter = _raceInstances.find(clientContext.roomUid);
    if (raceInstanceIter != _raceInstances.cend())
    {
      serverRaceClock = raceInstanceIter->second.ToRaceClock(
        std::chrono::steady_clock::now());
    }
  }

  protocol::AcCmdUserRaceTimerOK response{
    .clientRaceClock = command.clientClock,
    .serverRaceClock = serverRaceClock,};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RaceNetworkHandler::HandleLoadingComplete(
  ClientId clientId,
  const protocol::AcCmdCRLoadingComplete&)
{
  auto& clientContext = GetClientContext(clientId);
  std::scoped_lock lock(_raceInstancesMutex);

  if (auto& observedRaceInstance = GetRaceInstance(clientContext, false);
    observedRaceInstance.GetObservers().contains(clientContext.characterUid))
  {
    observedRaceInstance.SetObserverLoaded(clientContext.characterUid);
    return;
  }

  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& parameters = raceInstance.GetParameters();

  auto& tracker = raceInstance.GetTracker();
  auto& racer = tracker.GetRacer(
    clientContext.characterUid);

  // Guard against duplicate loading completes
  if (racer.state != tracker::RaceTracker::Racer::State::Loading)
    return;

  // Switch the racer to the racing state.
  racer.state = tracker::RaceTracker::Racer::State::Racing;

  // Snapshot mount stats so per-tick magic calculations don't hit the data store on every pos-update.
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [this, &racer, isInjuryEnabled = IsHorseInjuryEnabled(parameters.gameMode)](
      const data::Character& character)
    {
      GetServerInstance().GetDataDirector().GetHorse(character.mountUid()).Immutable(
        [this, &racer, isInjuryEnabled, characterLevel = character.level()](const data::Horse& horse)
        {
          racer.injuryTimePoint.reset();
          racer.injuredHorse = false;
          if (isInjuryEnabled)
            ScheduleHorseInjury(racer, characterLevel, horse);

          racer.mountStats = {
            .agility = horse.stats.agility(),
            .ambition = horse.stats.ambition(),
            .rush = horse.stats.rush(),
            .endurance = horse.stats.endurance(),
            .courage = horse.stats.courage(),
          };

          racer.potential = {
            .type = horse.potential.type(),
            .value = horse.potential.value(),
          };
        });

      const auto equipmentRecords = GetServerInstance().GetDataDirector().GetItemCache().Get(
        character.characterEquipment());

      std::vector<data::Tid> equippedTids;
      if (equipmentRecords)
      {
        for (const auto& equipmentRecord : *equipmentRecords)
        {
          data::Tid itemTid{data::InvalidTid};
          equipmentRecord.Immutable([&itemTid](const data::Item& item)
          {
            itemTid = item.tid();
          });
          equippedTids.emplace_back(itemTid);
        }
      }

      ApplyMountEquipmentStats(racer, equippedTids);
    });

  // Notify all clients in the room that this player's loading is complete
  const protocol::AcCmdCRLoadingCompleteNotify notify{
    .oid = racer.oid};
  this->Broadcast(raceInstance, notify);

  // Auto-complete loading for bots
  for (auto& [_, trackedRacer] : tracker.GetRacers())
  {
    if (not trackedRacer.IsBot())
      continue;

    if (trackedRacer.state != tracker::RaceTracker::Racer::State::Loading)
      continue;

    trackedRacer.state = tracker::RaceTracker::Racer::State::Racing;
    const protocol::AcCmdCRLoadingCompleteNotify trackedRacerLoadedNotify{
      .oid = trackedRacer.oid};
    this->Broadcast(raceInstance, trackedRacerLoadedNotify);
  }

  // Egg spawning mechanism

  // Character eligibility check
  const auto& isCharacterEligible = [this](data::Uid characterUid) -> bool
  {
    // Get character level to check min level
    uint32_t characterLevel{};
    GetServerInstance().GetDataDirector().GetCharacter(characterUid).Immutable(
      [&characterLevel](const data::Character& character)
      {
        characterLevel = character.level();
      });

    // Get configured minimum level required for egg spawning
    constexpr uint32_t MinCharLevelForEggSpawningKey = 61u;
    constexpr uint32_t DefaultMinCharLevelForEggSpawning = 12u;
    const auto& minCharacterLevelOpt = GetServerInstance().GetSystemContentRegistry().GetValue(
      MinCharLevelForEggSpawningKey);

    // Simple existence check in the system content registry, fallback to default
    const uint32_t minCharacterLevel = minCharacterLevelOpt.has_value() ?
      minCharacterLevelOpt.value() :
      DefaultMinCharLevelForEggSpawning;

    // If character level is above minimum level then character is eligible
    return characterLevel > minCharacterLevel;
  };

  // Randomness check
  const auto& shouldEggSpawn = [this]() -> bool
  {
    // Spawn chance (in percent) is configured in pets.yaml (eggs.spawnChance)
    const uint32_t spawnChance = GetServerInstance().GetPetRegistry().GetEggSpawnChance();
    return std::uniform_int_distribution<uint32_t>(1, 100)(server::util::GetRandomEngine()) <= spawnChance;
  };

  // Check gamemode eligibility
  // All teammodes including single (training, level 1 eggs only) can spawn eggs
  const bool isGameModeEligible =
    parameters.gameMode == protocol::GameMode::Speed or
    parameters.gameMode == protocol::GameMode::Magic;

  // If gamemode and character is eligible, and egg should spawn (chance)
  // then spawn egg
  const bool isEggSpawnEligible =
    isGameModeEligible and
    isCharacterEligible(clientContext.characterUid) and
    shouldEggSpawn();

  if (not isEggSpawnEligible)
    // Egg spawn not eligible, we are done here
    return;

  const protocol::AcCmdRCGameCreateClientItem spawnClientItem{
    .racerOid = racer.oid,
    .unk1 = 0};

  _commandServer.QueueCommand<decltype(spawnClientItem)>(
    clientId,
    [spawnClientItem]()
    {
      return spawnClientItem;
    });
}

void RaceNetworkHandler::HandleUserRaceFinal(
  ClientId clientId,
  const protocol::AcCmdUserRaceFinal& command)
{
  // todo: this should be verified as part of the anti cheat -
  //       we should track the race track progress and make sure it's linear
  //       and was done within reasonable timespan.

  const bool didNotFinish = command.raceTrackProgress >= 0.f;

  // debug
  {
    const std::chrono::hh_mm_ss raceTime{
      command.courseTime};
    spdlog::debug("[{}] AcCmdUserRaceFinal: {} {} {}",
      clientId,
      command.oid,
      didNotFinish
        ? "DNF"
        : std::format("{}:{}.{}",
            raceTime.minutes().count(),
            raceTime.seconds().count(),
            raceTime.subseconds().count()),
      command.raceTrackProgress);
  }

  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  // todo: sanity check for course time
  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.oid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  racer.state = tracker::RaceTracker::Racer::State::Finishing;
  racer.courseTime = didNotFinish
    ? tracker::InvalidCourseTime
    : static_cast<uint32_t>(command.courseTime.count());

  const protocol::AcCmdUserRaceFinalNotify notify{
    .oid = racer.oid,
    .courseTime = racer.courseTime};

  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleRaceResult(
  const ClientId clientId,
  [[maybe_unused]] const protocol::AcCmdCRRaceResult& command)
{
  const auto& clientContext = GetClientContext(clientId);

  {
    // Observers did not race, there is nothing to reward.
    std::scoped_lock lock(_raceInstancesMutex);
    const auto raceInstanceIter = _raceInstances.find(clientContext.roomUid);
    if (raceInstanceIter != _raceInstances.cend()
      && raceInstanceIter->second.GetObservers().contains(clientContext.characterUid))
    {
      return;
    }
  }

  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // todo:
  //  - record replays,
  //  - mount emblem unlocked
  //  - implement mount fatigue
  protocol::AcCmdCRRaceResultOK response{};
  protocol::AcCmdRCUpdateMountInfoNotify potentialNotify{
    .characterUid = clientContext.characterUid,
    .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::ProgressHorsePotential};
  bool potentialProgressed = false;

  characterRecord.Immutable(
    [this, &response, &potentialNotify, &potentialProgressed,
      gainedClassProgress = command.gainedClassProgress](const data::Character& character)
    {
      response.currentCarrots = character.carrots();

      GetServerInstance().GetDataDirector().GetHorse(character.mountUid()).Mutable(
        [this, &response, &potentialNotify, &potentialProgressed, gainedClassProgress](data::Horse& horse)
        {
          response.horseFatigue = static_cast<uint16_t>(
            horse.fatigue());

          if (horse.fatigue() < 1500)
            GetServerInstance().GetHorseRegistry().ApplyClassProgress(
            horse, gainedClassProgress);

          potentialProgressed =
            GetServerInstance().GetHorseRegistry().ApplyPotentialGrowth(horse) > 0;
          if (potentialProgressed)
            protocol::BuildProtocolHorse(potentialNotify.horse, horse);
        });
    });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  if (potentialProgressed)
  {
    _commandServer.QueueCommand<decltype(potentialNotify)>(
      clientId,
      [potentialNotify]()
      {
        return potentialNotify;
      });
  }
}

void RaceNetworkHandler::HandleP2PRaceResult(
  ClientId,
  const protocol::AcCmdCRP2PResult&)
{
  // const auto& clientContext = GetClientContext(clientId);

  // std::scoped_lock lock(_raceInstancesMutex);
  // auto& raceInstance = GetRaceInstance(clientContext);

  // protocol::AcCmdGameRaceP2PResult result{};
  // for (const auto & [uid, racer] : raceInstance.GetTracker().GetRacers())
  // {
  //   auto& protocolRacer = result.member1.emplace_back();
  //   protocolRacer.oid = racer.oid;
  // }

  // _commandServer.QueueCommand<decltype(result)>(clientId, [result](){return result;});
}

void RaceNetworkHandler::HandleP2PUserRaceResult(
  ClientId,
  const protocol::AcCmdUserRaceP2PResult&)
{
}

void RaceNetworkHandler::HandleAwardStart(
  ClientId clientId,
  const protocol::AcCmdCRAwardStart& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  protocol::AcCmdRCAwardNotify notify{
    .member1 = command.member1};

  // Send to clients not participating in races.
  raceInstance.GetRoom(
    [this, &notify, &raceInstance](const Room& room)
    {
      for (const auto& [characterUid, player] : room.GetPlayers())
      {
        // Whether the client is a participating racer that did not disconnect.
        bool isParticipatingRacer = false;
        if (raceInstance.GetTracker().IsRacer(characterUid))
        {
          auto& racer = raceInstance.GetTracker().GetRacer(
            characterUid);
          // todo: handle player reconnect instead of ignoring them here
          isParticipatingRacer = racer.state != tracker::RaceTracker::Racer::State::Disconnected;
        }

        if (isParticipatingRacer)
          continue;

        _commandServer.QueueCommand<decltype(notify)>(
          player.GetClientId(),
          [notify]()
          {
            return notify;
          });
      }
    });
}

void RaceNetworkHandler::HandleAwardEnd(
  ClientId clientId,
  const protocol::AcCmdCRAwardEnd&)
{
  // The client is done showing the award/result screen - apply any training
  // difficulty tier unlocked by the race that just ended.
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  const auto pendingAdvance = raceInstance.TakePendingDifficultyAdvance();
  if (not pendingAdvance)
    return;

  raceInstance.GetRoom(
    [this, &raceInstance, &pendingAdvance](Room& room)
    {
      auto& roomDetails = room.GetRoomDetails();
      roomDetails.npcDifficulty = pendingAdvance->nextDifficulty;
      roomDetails.courseId = pendingAdvance->mapBlockId;

      RefreshBotsForDifficulty(raceInstance, room, pendingAdvance->nextDifficulty);
    });

  const protocol::AcCmdCRChangeRoomOptionsNotify notify{
    .optionsBitfield = static_cast<protocol::RoomOptionType>(
      static_cast<uint16_t>(protocol::RoomOptionType::MapBlockId)
      | static_cast<uint16_t>(protocol::RoomOptionType::NpcDifficulty)),
    .mapBlockId = pendingAdvance->mapBlockId,
    .npcDifficulty = pendingAdvance->nextDifficulty};
  Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleStarPointGet(
  ClientId clientId,
  const protocol::AcCmdCRStarPointGet& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  const auto& gameModeTemplate = GetServerInstance().GetCourseRegistry().GetCourseGameModeInfo(
    static_cast<uint8_t>(raceInstance.GetGameModeId()));

  uint32_t gainedStarPoints = command.gainedStarPoints;
  if (racer.effects[race::SkillEffect::BufGauge] || racer.effects[race::SkillEffect::BufGaugeCritical]) {
    // TODO: Something sensible, idk what the bonus does
    gainedStarPoints *= 2;
  }

  racer.starPointValue = std::min(
    racer.starPointValue + gainedStarPoints,
    gameModeTemplate.starPointsMax);

  // Star point get (boost get) is only called in speed, should never give magic item
  protocol::AcCmdCRStarPointGetOK response{
    .characterOid = command.characterOid,
    .starPointValue = racer.starPointValue,
    .giveMagicItem = false
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RaceNetworkHandler::ScheduleHorseInjury(
  tracker::RaceTracker::Racer& racer,
  const uint32_t characterLevel,
  const data::Horse& horse)
{
  racer.injuryTimePoint.reset();

  // Characters below the starting injury level never injure their horse.
  constexpr uint32_t StartingInjuryLevelKey = 24;
  constexpr int32_t DefaultStartingInjuryLevel = 3;
  const int32_t startingInjuryLevel = GetServerInstance()
    .GetSystemContentRegistry()
    .GetValue(StartingInjuryLevelKey)
    .value_or(DefaultStartingInjuryLevel);
  if (static_cast<int64_t>(characterLevel) < startingInjuryLevel)
    return;

  // Whether the horse can get injured this race at all depends on its luck (0 to 4),
  // as last shown to the player. Chances per mille, by luck.
  constexpr std::array<uint32_t, 5> InjuryChancePerMille{230, 172, 115, 57, 0};
  const auto luck = std::min<uint32_t>(horse.luckState(), 4);
  const uint32_t chancePerMille = InjuryChancePerMille[luck];

  auto& randomEngine = server::util::GetRandomEngine();
  std::uniform_int_distribution<uint32_t> chanceDist(0, 999);
  const uint32_t roll = chanceDist(randomEngine);
  const bool isInjuryPossible = roll < chancePerMille;

  if (not isInjuryPossible)
    return;

  // The first play event that can injure the horse from 30 to 149 seconds
  // into the race does.
  std::uniform_int_distribution<uint32_t> delayDist(30, 149);
  const uint32_t delaySeconds = delayDist(randomEngine);
  racer.injuryTimePoint = std::chrono::steady_clock::now()
    + std::chrono::seconds(delaySeconds);
}

void RaceNetworkHandler::HandleMountInjuryPlayEvent(
  const ClientId clientId,
  const protocol::AcCmdCRMountInjuryPlayEvent& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  TryInjureHorse(raceInstance, clientContext.characterUid, command.playEvent, false);
}

void RaceNetworkHandler::TryInjureHorse(
  RaceInstance& raceInstance,
  const data::Uid characterUid,
  const uint32_t playEvent,
  const bool isServerCheck)
{
  if (raceInstance.GetStage() != RaceInstance::Stage::Racing
    || not IsHorseInjuryEnabled(raceInstance.GetParameters().gameMode)
    || not raceInstance.GetTracker().IsRacer(characterUid))
  {
    return;
  }

  auto& racer = raceInstance.GetTracker().GetRacer(characterUid);

  // The client reports play events all the time, so both a new injury and an
  // already injured horse getting worse go through the luck roll of the race,
  // and only happen once its injury time came.
  if (not racer.injuryTimePoint.has_value()
    || std::chrono::steady_clock::now() < racer.injuryTimePoint.value())
  {
    return;
  }

  protocol::AcCmdRCUpdateMountInfoNotify notify{
    .characterUid = characterUid,
    .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::UpdateInjuryState};
  uint32_t injury = injury::State::None;

  data::Uid mountUid = data::InvalidUid;
  GetServerInstance().GetDataDirector().GetCharacter(characterUid).Immutable(
    [&mountUid](const data::Character& character)
    {
      mountUid = character.mountUid();
    });

  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorse(mountUid);
  if (not horseRecord.IsAvailable())
    return;

  horseRecord.Mutable(
    [&notify, &injury, playEvent, isServerCheck](data::Horse& horse)
    {
      const auto nextInjury = injury::GetInjuryForEvent(
        playEvent, horse.mountCondition.injury(), isServerCheck);
      if (not nextInjury.has_value())
        return;

      // Low grade horses do not get the heavier kinds of injury.
      const auto* injuryInfo = injury::FindInjuryInfo(nextInjury.value());
      if (injuryInfo == nullptr || horse.grade() < injuryInfo->minGrade)
        return;

      horse.mountCondition.injury() = nextInjury.value();
      // A minor injury heals on its own after a few races and days, a severe one does not.
      horse.mountCondition.injuryHealCount() = injury::IsMinorInjury(nextInjury.value())
        ? injury::NaturalHealCount
        : 0;
      protocol::BuildProtocolHorse(notify.horse, horse);
      injury = nextInjury.value();
    });

  if (injury == injury::State::None)
    return;

  // At most one injury per race.
  racer.injuryTimePoint.reset();
  racer.injuredHorse = true;

  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleRequestSpur(
  ClientId clientId,
  const protocol::AcCmdCRRequestSpur& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  const auto& gameModeTemplate = GetServerInstance().GetCourseRegistry().GetCourseGameModeInfo(
    static_cast<uint8_t>(raceInstance.GetGameModeId()));

  if (racer.starPointValue < gameModeTemplate.spurConsumeStarPoints)
    throw std::runtime_error("Client is dead ass cheating (or is really desynced)");

  racer.starPointValue -= gameModeTemplate.spurConsumeStarPoints;

  protocol::AcCmdCRRequestSpurOK response{
    .characterOid = command.characterOid,
    .activeBoosters = command.activeBoosters,
    .startPointValue = racer.starPointValue,
    .comboBreak = command.comboBreak};

  protocol::AcCmdCRStarPointGetOK starPointResponse{
    .characterOid = command.characterOid,
    .starPointValue = racer.starPointValue,
    .giveMagicItem = false
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  _commandServer.QueueCommand<decltype(starPointResponse)>(
    clientId,
    [starPointResponse]()
    {
      return starPointResponse;
    });

  // Bots have no horse to injure.
  if (not racer.IsBot())
    TryInjureHorse(raceInstance, clientContext.characterUid, injury::PlayEvent::Spur, true);
}

void RaceNetworkHandler::HandleHurdleClearResult(
  ClientId clientId,
  const protocol::AcCmdCRHurdleClearResult& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  protocol::AcCmdCRHurdleClearResultOK response{
    .characterOid = command.characterOid,
    .hurdleClearType = command.hurdleClearType,
    .jumpCombo = 0,
    .unk3 = 0
  };

  // Give magic item is calculated later
  protocol::AcCmdCRStarPointGetOK starPointResponse{
    .characterOid = command.characterOid,
    .starPointValue = racer.starPointValue,
    .giveMagicItem = false
  };

  const registry::GameModeId effectiveGameMode = raceInstance.GetGameModeId();
  const auto& gameModeTemplate = GetServerInstance().GetCourseRegistry().GetCourseGameModeInfo(
    static_cast<uint8_t>(effectiveGameMode));

  switch (command.hurdleClearType)
  {
    case protocol::AcCmdCRHurdleClearResult::HurdleClearType::Perfect:
    {
      // Perfect jump over the hurdle.
      racer.jumpComboValue = std::min(
        static_cast<uint32_t>(99),
        racer.jumpComboValue + 1);

      if (effectiveGameMode == static_cast<registry::GameModeId>(protocol::GameMode::Speed))
      {
        // Only send jump combo if it is a speed race
        response.jumpCombo = racer.jumpComboValue;
      }

      // Calculate max applicable combo
      const auto& applicableComboCount = std::min(
        gameModeTemplate.perfectJumpMaxBonusCombo,
        racer.jumpComboValue);
      // Calculate max combo count * perfect jump boost unit points
      const auto& gainedStarPointsFromCombo = applicableComboCount * gameModeTemplate.perfectJumpUnitStarPoints;
      // Add boost points to character boost tracker
      racer.starPointValue = std::min(
        racer.starPointValue + gameModeTemplate.perfectJumpStarPoints + gainedStarPointsFromCombo,
        gameModeTemplate.starPointsMax);

      // Update boost gauge
      starPointResponse.starPointValue = racer.starPointValue;
      break;
    }
    case protocol::AcCmdCRHurdleClearResult::HurdleClearType::Good:
    case protocol::AcCmdCRHurdleClearResult::HurdleClearType::DoubleJumpOrGlide:
    {
      // Not a perfect jump over the hurdle, reset the jump combo.
      racer.jumpComboValue = 0;
      response.jumpCombo = racer.jumpComboValue;

      uint32_t gainedStarPoints = gameModeTemplate.goodJumpStarPoints;
      if (racer.effects[race::SkillEffect::BufGauge] || racer.effects[race::SkillEffect::BufGaugeCritical]) {
        // TODO: Something sensible, idk what the bonus does
        gainedStarPoints *= 2;
      }

      // Increment boost gauge by a good jump
      racer.starPointValue = std::min(
        racer.starPointValue + gainedStarPoints,
        gameModeTemplate.starPointsMax);

      // Update boost gauge
      starPointResponse.starPointValue = racer.starPointValue;
      break;
    }
    case protocol::AcCmdCRHurdleClearResult::HurdleClearType::Collision:
    {
      // A collision with hurdle, reset the jump combo.
      racer.jumpComboValue = 0;
      response.jumpCombo = racer.jumpComboValue;
      break;
    }
    default:
    {
      spdlog::warn("Unhandled hurdle clear type {}",
        static_cast<uint8_t>(command.hurdleClearType));
      return;
    }
  }

  // Needs to be assigned after hurdle clear result calculations
  // Triggers magic item request when set to true (if gamemode is magic and magic gauge is max)
  starPointResponse.giveMagicItem =
    effectiveGameMode == static_cast<registry::GameModeId>(protocol::GameMode::Magic) &&
    racer.starPointValue >= gameModeTemplate.starPointsMax &&
    not racer.magicItem.has_value() &&
    command.hurdleClearType == protocol::AcCmdCRHurdleClearResult::HurdleClearType::Perfect;

  // Update the star point value if the jump was not a collision.
  if (command.hurdleClearType != protocol::AcCmdCRHurdleClearResult::HurdleClearType::Collision)
  {
    _commandServer.QueueCommand<decltype(starPointResponse)>(
      clientId,
      [clientId, starPointResponse]()
      {
        return starPointResponse;
      });
  }

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [clientId, response]()
    {
      return response;
    });
}

void RaceNetworkHandler::HandleStartingRate(
  ClientId clientId,
  const protocol::AcCmdCRStartingRate& command)
{
  // TODO: check for sensible values
  if (command.unk1 < 1 && command.boostGained < 1)
  {
    // Velocity and boost gained is not valid
    // TODO: throw?
    return;
  }

  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  const auto& gameModeTemplate = GetServerInstance().GetCourseRegistry().GetCourseGameModeInfo(
    static_cast<uint8_t>(raceInstance.GetGameModeId()));

  // TODO: validate boost gained against a table and determine good/perfect start
  racer.starPointValue = std::min(
    racer.starPointValue + command.boostGained,
    gameModeTemplate.starPointsMax);

  // Only send this on good/perfect starts
  protocol::AcCmdCRStarPointGetOK response{
    .characterOid = command.characterOid,
    .starPointValue = racer.starPointValue,
    .giveMagicItem = false // TODO: this would never give a magic item on race start, right?
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [clientId, response]()
    {
      return response;
    });
}

void RaceNetworkHandler::HandleRaceUserPos(
  const ClientId clientId,
  const protocol::AcCmdUserRaceUpdatePos& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.oid);
  if (controlledRacer == nullptr)
  {
    throw std::runtime_error(
      "Client tried to perform action on behalf of different racer");
  }
  auto& racer = *controlledRacer;

  // TODO: player position anticheat

  racer.worldPosition = command.position;
  racer.raceProgress = command.progress;
}

void RaceNetworkHandler::HandleChat(
  const ClientId clientId,
  const protocol::AcCmdCRChat& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Perform moderation before proceeding with chat processing
  const auto verdict = _serverInstance.GetChatSystem().ProcessChatMessage(
    clientContext.characterUid, command.message);

  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  std::string characterName;
  characterRecord.Immutable([&characterName](const data::Character& character)
  {
    characterName = character.name();
  });

  const auto& userName = clientContext.userName;

  std::vector<protocol::AcCmdCRChatNotify> response;
  const bool isCommand = verdict.commandVerdict.has_value();

  if (isCommand)
  {
    for (const auto& line : verdict.commandVerdict->result)
    {
      response.emplace_back(protocol::AcCmdCRChatNotify{
        .message = line,
        .author = "",
        .isSystem = true});
    }
  }
  else
  {
    if (verdict.isMuted)
    {
      if (verdict.isPrevented)
      {
        spdlog::info("[Room {}] (prevented) {} ({}): {}",
          clientContext.roomUid,
          characterName,
          userName,
          command.message);
      }
      else
      {
        spdlog::info("[Room {}] (muted) {} ({}): {}",
          clientContext.roomUid,
          characterName,
          userName,
          command.message);
      }
      protocol::AcCmdCRChatNotify notify{
        .message  = verdict.message,
        .author   = verdict.isPrevented ? "AutoMod" : "System",
        .isSystem = true};
      _commandServer.QueueCommand<decltype(notify)>(clientId, [notify](){ return notify; });
      return;
    }

    spdlog::info("[Room {}] {} ({}): {}",
      clientContext.roomUid,
      characterName,
      userName,
      command.message);

    response.emplace_back(protocol::AcCmdCRChatNotify{
      .message = verdict.message,
      .author = characterName,
      .isSystem = false,});
  }

  if (isCommand)
  {
    for (const auto& notify : response)
    {
      _commandServer.QueueCommand<protocol::AcCmdCRChatNotify>(
        clientId,
        [notify]{ return notify; });
    }
  }
  else
  {
    std::scoped_lock lock(_raceInstancesMutex);
    // Don't check racer since chat can be sent either
    // in the waiting room or during a race.
    const auto& raceInstance = GetRaceInstance(clientContext, false);
    for (const auto& notify : response)
    {
      this->Broadcast(raceInstance, notify);
    }
  }
}

void RaceNetworkHandler::HandleRelayCommand(
  ClientId clientId,
  const protocol::AcCmdCRRelayCommand& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Create relay notify message
  protocol::AcCmdCRRelayCommandNotify notify{
    .member1 = command.member1,
    .member2 = command.member2};

  std::scoped_lock lock(_raceInstancesMutex);
  // Get the room instance for this client.
  // Observers may request the relay too, so do not check for a racer.
  const auto& raceInstance = GetRaceInstance(clientContext, false);
  if (not raceInstance.GetTracker().IsRacer(clientContext.characterUid)
    && not raceInstance.GetObservers().contains(clientContext.characterUid))
  {
    return;
  }

  // Relay the command to all other clients in the room
  this->BroadcastExceptCharacterUid(
    raceInstance,
    notify,
    clientContext.characterUid);
}

void RaceNetworkHandler::HandleRelay(
  ClientId clientId,
  const protocol::AcCmdCRRelay& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Create relay notify message
  protocol::AcCmdCRRelayNotify notify{
    .fromOid = command.fromOid,
    .toOid = command.toOid,
    .payloadType = command.payloadType,
    .data = std::move(command.data),};

  switch (command.payloadType)
  {
    case protocol::relay::RelayCommandId::Snapshot:
    {
      // Do anything related to `command.snapshot`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::SyncProgress:
    {
      // Do anything related to `command.syncProgress`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::SetTargetStateEnabled:
    case protocol::relay::RelayCommandId::SetTargetStateDisabled:
    {
      // Do anything related to `command.setTargetState`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::NetSetState:
    {
      // Do anything related to `command.netSetState`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::NetSetLayerAnimation:
    {
      // Do anything related to `command.netSetLayerAnimation`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::SyncGoalIn:
    {
      // Do anything related to `command.syncGoalIn`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::SpurLevel:
    {
      // Do anything related to `command.spurLevel`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::SlidingMotion:
    {
      // Do anything related to `command.slidingMotion`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::BroadcastCharacterUid:
    {
      // Do anything related to `command.broadcastCharacterUid`, if needed
      break;
    }
    case protocol::relay::RelayCommandId::ResetPosOther:
    {
      // Do anything related to `command.resetPosOther`, if needed
      break;
    }
    default:
    {
      const std::string header = command.toOid == 0 ?
        std::format("{:#x}->Broadcast", command.fromOid) :
        std::format("{:#x}->{:#x}",
          command.fromOid,
          command.toOid);

      spdlog::warn("Relay payload from client '{}', with oids {}, sent an unrecognised relay payload type '{:#04x}': {:02X}",
        clientId,
        header,
        static_cast<uint16_t>(command.payloadType),
        spdlog::to_hex(command.data));
      break;
    }
  }

  std::scoped_lock lock(_raceInstancesMutex);
  // Get the room instance for this client
  const auto& raceInstance = GetRaceInstance(clientContext, false);

  // Observers have no racer, the others must not receive anything on their behalf.
  if (raceInstance.GetObservers().contains(clientContext.characterUid))
    return;

  if (not raceInstance.GetTracker().IsRacer(clientContext.characterUid))
    throw std::runtime_error("Client tried to relay a packet without being a racer");

  // Relay the command to all other clients in the room

  // TODO: potential improvement - instead of blindly broadcasting to room,
  // forward packet to recepient if `toOid` is non-zero.
  this->BroadcastExceptCharacterUid(raceInstance, notify, clientContext.characterUid);
}

void RaceNetworkHandler::HandleUserRaceActivateInteractiveEvent(
  ClientId clientId,
  const protocol::AcCmdUserRaceActivateInteractiveEvent& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  // Get the sender's OID from the room tracker
  auto& racer = raceInstance.GetTracker().GetRacer(clientContext.characterUid);

  protocol::AcCmdUserRaceActivateInteractiveEvent notify{
    .member1 = command.member1,
    .characterOid = racer.oid, // sender oid
    .member3 = command.member3
  };

  // Broadcast to all clients in the room
  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleUserRaceActivateEvent(
  ClientId clientId,
  const protocol::AcCmdUserRaceActivateEvent& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& racer = raceInstance.GetTracker().GetRacer(clientContext.characterUid);

  // Check if event is throttled, or add event if it is a new one
  if (raceInstance.GetTracker().IsEventThrottled(command.eventId))
  {
    // Event throttled
    return;
  }

  // Schedule a deactivate event notify
  _scheduler.Queue([this, clientId, eventId = command.eventId]()
  {
    protocol::AcCmdUserRaceDeactivateEvent deactivateCommand{
      .eventId = eventId};
    this->HandleUserRaceDeactivateEvent(clientId, deactivateCommand);
  }, std::chrono::steady_clock::now() + tracker::EventThrottleDuration);

  // Broadcast to all active racers in the race
  const protocol::AcCmdUserRaceActivateEventNotify notify{
    .eventId = command.eventId,
    .characterOid = racer.oid};
  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleUserRaceDeactivateEvent(
  ClientId clientId,
  const protocol::AcCmdUserRaceDeactivateEvent& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& racer = raceInstance.GetTracker().GetRacer(clientContext.characterUid);

  // Check if event is throttled, or add event if it is a new one
  if (raceInstance.GetTracker().IsEventThrottled(command.eventId))
  {
    // Event throttled
    return;
  }

  // Broadcast to all active racers in the race
  const protocol::AcCmdUserRaceDeactivateEventNotify notify{
    .eventId = command.eventId,
    .characterOid = racer.oid};
  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::HandleRequestMagicItem(
  const ClientId clientId,
  const protocol::AcCmdCRRequestMagicItem& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& parameters = raceInstance.GetParameters();
  [[unlikely]] if (parameters.gameMode == protocol::GameMode::Mission)
  {
    return;
  }

  auto& tracker = raceInstance.GetTracker();

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    spdlog::warn("Client tried to perform action on behalf of different racer");
    return;
  }
  auto& racer = *controlledRacer;
  const data::Uid racerUid = tracker.GetCharacterUidByOid(command.characterOid);

  const auto& gameModeTemplate = GetServerInstance().GetCourseRegistry().GetCourseGameModeInfo(
    static_cast<uint8_t>(parameters.gameMode));

  spdlog::info(
    "Racer '{}' (uid '{}') requested magic item",
    racer.oid,
    clientContext.characterUid);

  // Only assign + respond if the gauge is full and the racer is empty-handed.
  // Anything else (stale request, duplicate after assignment, request while holding an item) drops.
  if (racer.magicItem.has_value())
  {
    spdlog::warn(
      "Racer '{}' (uid '{}') requested magic item but is already holding item {}",
      racer.oid,
      clientContext.characterUid,
      racer.magicItem.value());
    return;
  }

  if (racer.starPointValue < gameModeTemplate.starPointsMax)
  {
    spdlog::warn(
      "Racer '{}' (uid '{}') requested magic item with insufficient gauge ({} / {})",
      racer.oid,
      clientContext.characterUid,
      racer.starPointValue,
      gameModeTemplate.starPointsMax);
    return;
  }

  racer.starPointValue = 0;

  protocol::AcCmdCRStarPointGetOK starPointResponse{
    .characterOid = command.characterOid,
    .starPointValue = racer.starPointValue,
    .giveMagicItem = false};

  _commandServer.QueueCommand<decltype(starPointResponse)>(
    clientId,
    [starPointResponse]
    {
      return starPointResponse;
    });

  GrantMagicItem(raceInstance, clientId, racerUid, clientContext.characterUid, racer);
}

void RaceNetworkHandler::GrantMagicItem(
  RaceInstance& raceInstance,
  const ClientId clientId,
  const data::Uid racerUid,
  const data::Uid senderCharacterUid,
  tracker::RaceTracker::Racer& racer)
{
  const auto& magicItemSlotInfo = race::MagicSystem::RandomMagicItem(
    _serverInstance.GetMagicRegistry(),
    raceInstance.GetTracker(),
    racerUid);
  racer.magicItem.emplace(magicItemSlotInfo.type);
  ++racer.magicItemGeneration;

  spdlog::info(
    "Racer '{}' (uid '{}') was granted magic item {}",
    racer.oid,
    racerUid,
    magicItemSlotInfo.type);

  const protocol::AcCmdCRRequestMagicItemOK response{
    .characterOid = racer.oid,
    .magicItemId = racer.magicItem.value(),
    .member3 = 0};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]
    {
      return response;
    });

  // Notify other racers that racer is holding the magic item
  const protocol::AcCmdCRRequestMagicItemNotify notify{
    .magicItemId = response.magicItemId,
    .characterOid = response.characterOid};
  this->BroadcastExceptCharacterUid(raceInstance, notify, senderCharacterUid);

  if (racer.IsBot())
    ScheduleBotMagicCast(raceInstance, racerUid);
}

void RaceNetworkHandler::ScheduleBotMagicCast(
  RaceInstance& raceInstance,
  const data::Uid botUid)
{
  auto& bot = raceInstance.GetTracker().GetRacer(botUid);
  if (not bot.IsBot() || not bot.magicItem.has_value())
    return;

  const auto& slotInfo = GetServerInstance().GetMagicRegistry().GetSlotInfo(
    bot.magicItem.value());
  if (slotInfo.basicType != race::MagicType::FireBall)
    return;

  // Cast 2 to 5 seconds after the pickup.
  std::uniform_int_distribution<uint32_t> delayDist(2000, 4999);
  const auto castDelay = std::chrono::milliseconds(
    delayDist(server::util::GetRandomEngine()));

  _scheduler.Queue(
    [this, roomUid = raceInstance.GetRoomUid(), botUid, generation = bot.magicItemGeneration]()
    {
      std::scoped_lock raceInstanceLock(_raceInstancesMutex);

      const auto raceInstanceIter = _raceInstances.find(roomUid);
      if (raceInstanceIter == _raceInstances.cend())
        return;

      auto& raceInstance = raceInstanceIter->second;
      if (raceInstance.GetStage() != RaceInstance::Stage::Racing
        || not raceInstance.GetTracker().IsRacer(botUid))
      {
        return;
      }

      const auto& queuedBot = raceInstance.GetTracker().GetRacer(botUid);
      // The bot finished, lost the spell or got a new one in the meantime.
      if (queuedBot.state != tracker::RaceTracker::Racer::State::Racing
        || not queuedBot.magicItem.has_value()
        || queuedBot.magicItemGeneration != generation)
      {
        return;
      }

      CastBotMagicItem(raceInstance, botUid);
    },
    Scheduler::Clock::now() + castDelay);
}

void RaceNetworkHandler::CastBotMagicItem(
  RaceInstance& raceInstance,
  const data::Uid botUid)
{
  auto& tracker = raceInstance.GetTracker();
  auto& bot = tracker.GetRacer(botUid);

  const auto controllerClientId = FindRacerClientId(raceInstance, botUid);
  if (not controllerClientId)
    return;

  // Rank the racers still in the race by progress, leader first.
  std::vector<const tracker::RaceTracker::Racer*> ranking;
  for (const auto& racer : tracker.GetRacers() | std::views::values)
  {
    if (racer.state == tracker::RaceTracker::Racer::State::Disconnected)
      continue;
    ranking.emplace_back(&racer);
  }

  std::ranges::stable_sort(
    ranking,
    [](const auto* lhs, const auto* rhs)
    {
      return lhs->raceProgress > rhs->raceProgress;
    });

  const auto placeIter = std::ranges::find(ranking, &bot);
  const auto place = static_cast<size_t>(std::distance(ranking.begin(), placeIter));

  constexpr float TargetRange = 0.02f;
  const auto isInRange = [&bot](const tracker::RaceTracker::Racer& racer)
  {
    return racer.raceProgress < bot.raceProgress + TargetRange;
  };

  auto& randomEngine = server::util::GetRandomEngine();
  std::uniform_int_distribution<uint32_t> levelDist(0, 3);
  std::uniform_int_distribution<uint32_t> permilleDist(0, 999);

  std::vector<tracker::Oid> requestedTargets;
  if (placeIter != ranking.end()
    && place > 0
    && levelDist(randomEngine) < bot.botConfig->aiDifficulty)
  {
    size_t targetPlace = place - 1;
    for (const uint32_t chance : {700u, 300u})
    {
      if (targetPlace > 0
        && isInRange(*ranking[targetPlace - 1])
        && permilleDist(randomEngine) < chance)
      {
        --targetPlace;
      }
    }

    if (isInRange(*ranking[targetPlace]))
      requestedTargets.emplace_back(ranking[targetPlace]->oid);
  }

  const auto& magicSlotInfo = ConsumeCriticalAura(
    raceInstance,
    bot,
    GetServerInstance().GetMagicRegistry().GetSlotInfo(bot.magicItem.value()));

  const auto targetList = ResolveMagicTargets(raceInstance, magicSlotInfo, requestedTargets);
  const uint16_t effectInstanceId = tracker.GetNextEffectInstanceIdAndIncrementBy(1u);

  spdlog::debug(
    "Bot '{}' (uid '{}') casts magic item {} with target list {}",
    bot.oid,
    botUid,
    magicSlotInfo.type,
    targetList);

  // The controller gets the reply it would get had it cast the spell itself,
  // everyone else the usual notify.
  const protocol::AcCmdCRUseMagicItemOK response{
    .characterOid = bot.oid,
    .magicItemId = magicSlotInfo.type,
    .targetList = targetList,
    .effectInstanceId = effectInstanceId,
    .unk4 = magicSlotInfo.castingTime};

  _commandServer.QueueCommand<decltype(response)>(
    *controllerClientId,
    [response]
    {
      return response;
    });

  const protocol::AcCmdCRUseMagicItemNotify usageNotify{
    .characterOid = bot.oid,
    .magicItemId = magicSlotInfo.type,
    .targetList = targetList,
    .effectInstanceId = effectInstanceId,
    .unk4 = magicSlotInfo.castingTime};

  this->BroadcastExceptCharacterUid(
    raceInstance,
    usageNotify,
    raceInstance.GetBotControllerUid());

  ApplyImmediateMagicEffects(
    raceInstance,
    bot,
    magicSlotInfo,
    effectInstanceId,
    static_cast<uint16_t>(targetList.size()));

  bot.magicItem.reset();
}

void RaceNetworkHandler::GrantOnePlusOneMagicItem(
  RaceInstance& raceInstance,
  const tracker::Oid attackerOid)
{
  auto& racers = raceInstance.GetTracker().GetRacers();
  const auto attackerIter = race::MagicSystem::FindRacerByOid(racers, attackerOid);
  if (attackerIter == racers.end())
    return;

  auto& attackerRacer = attackerIter->second;

  if (attackerRacer.magicItem.has_value())
    return;

  if (not PotentialSystem::GrantsExtraMagicItem(
    GetServerInstance().GetHorseRegistry(), attackerRacer.potential))
  {
    return;
  }

  const auto attackerClientId = FindRacerClientId(raceInstance, attackerIter->first);
  if (not attackerClientId)
    return;

  // The item goes to the client simulating the racer: the racer itself, or a bot's controller.
  const data::Uid receiverUid = attackerRacer.IsBot()
    ? raceInstance.GetBotControllerUid()
    : attackerIter->first;

  GrantMagicItem(raceInstance, *attackerClientId, attackerIter->first, receiverUid, attackerRacer);
}

void RaceNetworkHandler::AcknowledgeEmptyMagicUse(
  const ClientId clientId,
  const tracker::Oid characterOid)
{
  const protocol::AcCmdCRUseMagicItemOK response{
    .characterOid = characterOid};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]
    {
      return response;
    });
}

const registry::Magic::SlotInfo& RaceNetworkHandler::ConsumeCriticalAura(
  RaceInstance& raceInstance,
  tracker::RaceTracker::Racer& racer,
  const registry::Magic::SlotInfo& magicSlotInfo)
{
  constexpr std::array auraEffectIds{
    race::SkillEffect::BufPower,
    race::SkillEffect::BufPowerCritical};

  const bool hasAura = std::ranges::any_of(
    auraEffectIds,
    [&racer](const uint32_t effectId)
    {
      return racer.effects[effectId];
    });

  // A spell with no critical variant leaves the aura in place for the next cast.
  if (not hasAura || magicSlotInfo.criticalType == 0)
    return magicSlotInfo;

  for (const uint32_t effectId : auraEffectIds)
  {
    if (racer.effects[effectId])
      RemoveEffect(raceInstance, racer, effectId);
  }

  return GetServerInstance().GetMagicRegistry().GetSlotInfo(magicSlotInfo.criticalType);
}

std::vector<tracker::Oid> RaceNetworkHandler::ResolveMagicTargets(
  RaceInstance& raceInstance,
  const registry::Magic::SlotInfo& magicSlotInfo,
  const std::vector<tracker::Oid>& targetList)
{
  auto resolvedTargetList = targetList;
  if (magicSlotInfo.type == race::MagicType::DarkFire)
  {
    resolvedTargetList.resize(1);
    return resolvedTargetList;
  }

  if (magicSlotInfo.basicType == race::MagicType::Summon && not resolvedTargetList.empty())
  {
    auto& racers = raceInstance.GetTracker().GetRacers();
    const auto targetIter = race::MagicSystem::FindRacerByOid(racers, resolvedTargetList.front());

    if (targetIter == racers.end()
      || targetIter->second.pendingMagicTarget.has_value()
      || race::MagicSystem::IsDowned(targetIter->second))
      resolvedTargetList.clear();
  }

  return resolvedTargetList;
}

void RaceNetworkHandler::ReserveMagicTarget(
  RaceInstance& raceInstance,
  const tracker::Oid casterOid,
  const tracker::Oid targetOid,
  const uint16_t effectInstanceId)
{
  auto& racers = raceInstance.GetTracker().GetRacers();
  const auto targetIter = race::MagicSystem::FindRacerByOid(racers, targetOid);
  if (targetIter == racers.end())
    return;

  targetIter->second.pendingMagicTarget = {
    .casterOid = casterOid,
    .effectInstanceId = effectInstanceId};

  constexpr auto MagicTargetReservationLifetime = std::chrono::seconds(10);

  _scheduler.Queue(
    [this, roomUid = raceInstance.GetRoomUid(), targetCharacterUid = targetIter->first,
      effectInstanceId]
    {
      std::scoped_lock lock(_raceInstancesMutex);
      const auto raceInstanceIter = _raceInstances.find(roomUid);
      if (raceInstanceIter == _raceInstances.cend())
        return;
      auto& tracker = raceInstanceIter->second.GetTracker();
      if (not tracker.IsRacer(targetCharacterUid))
        return;

      auto& pendingMagicTarget = tracker.GetRacer(targetCharacterUid).pendingMagicTarget;
      if (pendingMagicTarget.has_value()
        && not pendingMagicTarget->started
        && pendingMagicTarget->effectInstanceId == effectInstanceId)
      {
        pendingMagicTarget.reset();
      }
    },
    Scheduler::Clock::now() + MagicTargetReservationLifetime);
}

void RaceNetworkHandler::QueueIceWallExpiry(
  RaceInstance& raceInstance,
  const uint32_t magicType,
  const uint16_t firstObstacleInstanceId,
  const uint16_t obstacleInstanceCount)
{
  constexpr auto IceWallLifetime = std::chrono::seconds(4);

  _scheduler.Queue(
    [this, magicType, firstObstacleInstanceId, obstacleInstanceCount,
      roomUid = raceInstance.GetRoomUid()]
    {
      std::scoped_lock lock(_raceInstancesMutex);
      const auto raceInstanceIter = _raceInstances.find(roomUid);
      if (raceInstanceIter == _raceInstances.cend())
        return;

      for (uint16_t index = 0; index < obstacleInstanceCount; ++index)
      {
        raceInstanceIter->second.GetTracker().RemoveIceWallObstacle(
          static_cast<uint16_t>(firstObstacleInstanceId + index));
      }

      this->Broadcast(
        raceInstanceIter->second,
        protocol::AcCmdRCMagicExpire{
          .magicType = magicType,
          .firstObstacleInstanceId = static_cast<uint16_t>(firstObstacleInstanceId),
          .obstacleInstanceCount = 3,
          .breakdown = 0});
    },
    Scheduler::Clock::now() + IceWallLifetime);
}

void RaceNetworkHandler::ApplyImmediateMagicEffects(
  RaceInstance& raceInstance,
  const tracker::RaceTracker::Racer& racer,
  const registry::Magic::SlotInfo& magicSlotInfo,
  const uint16_t effectInstanceId,
  const uint16_t obstacleInstanceCount)
{
  // Shield, Booster and HotRodding buff the caster themselves.
  if (race::MagicSystem::IsSelfCast(magicSlotInfo.type))
  {
    this->ScheduleSkillEffect(raceInstance, racer.oid, racer.oid, magicSlotInfo, effectInstanceId);
    return;
  }

  // An ice wall has no per-racer effect, only obstacles that expire on their own.
  if (race::MagicSystem::IsIceWall(magicSlotInfo.type))
  {
    this->QueueIceWallExpiry(
      raceInstance,
      magicSlotInfo.type,
      effectInstanceId,
      obstacleInstanceCount);
    return;
  }

  // BufPower, BufGauge and BufSpeed buff the caster and, in team modes, their team.
  if (race::MagicSystem::IsTeamBuff(magicSlotInfo.type))
  {
    for (auto& otherRacer : raceInstance.GetTracker().GetRacers() | std::views::values)
    {
      const bool isSelf = racer.oid == otherRacer.oid;
      const bool isTeamMate = racer.team != tracker::RaceTracker::Racer::Team::Solo
        && racer.team == otherRacer.team;

      if (isSelf || isTeamMate)
      {
        this->ScheduleSkillEffect(
          raceInstance, racer.oid, otherRacer.oid, magicSlotInfo, effectInstanceId);
      }
    }
  }
}

void RaceNetworkHandler::HandleUseMagicItem(
  const ClientId clientId,
  const protocol::AcCmdCRUseMagicItem& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    spdlog::warn("Client tried to perform action on behalf of different racer");
    return;
  }
  auto& racer = *controlledRacer;

  // Nothing to cast — acknowledge anyway so the client drops its held item indicator.
  if (not racer.magicItem.has_value() || command.magicItemId == 0)
  {
    if (not racer.magicItem.has_value())
    {
      spdlog::warn(
        "Racer '{}' (uid '{}') attempted to use magic item {} while holding nothing",
        racer.oid,
        clientContext.characterUid,
        command.magicItemId);
    }
    
    if (command.magicItemId == 0)
    {
      spdlog::warn(
        "Racer '{}' (uid '{}') attempted to use invalid magic item {}",
        racer.oid,
        clientContext.characterUid,
        command.magicItemId);
    }

    racer.magicItem.reset();
    AcknowledgeEmptyMagicUse(clientId, command.characterOid);
    return;
  }

  if (racer.magicItem.value() != command.magicItemId)
  {
    spdlog::warn(
      "Racer '{}' (uid '{}') attempted to use magic item {} but was holding item {}",
      racer.oid,
      clientContext.characterUid,
      command.magicItemId,
      racer.magicItem.value());
  }

  if (not GetServerInstance().GetMagicRegistry().GetSlotInfoMap().contains(command.magicItemId))
  {
    spdlog::warn(
      "Racer '{}' (uid '{}') tried to use unknown magic item id {}",
      racer.oid,
      clientContext.characterUid,
      command.magicItemId);
    return;
  }

  spdlog::info(
    "Racer '{}' (uid '{}') used magic item {} (held {}) with target list {}",
    racer.oid,
    clientContext.characterUid,
    command.magicItemId,
    racer.magicItem.value(),
    command.targetList);

  const auto& magicSlotInfo = ConsumeCriticalAura(
    raceInstance,
    racer,
    GetServerInstance().GetMagicRegistry().GetSlotInfo(command.magicItemId));

  const auto targetList = ResolveMagicTargets(raceInstance, magicSlotInfo, command.targetList);

  // An ice wall claims one effect instance id per obstacle it places, everything else claims one.
  const auto obstacleInstanceCount = static_cast<uint16_t>(command.targetList.size());
  const uint16_t effectInstanceId = raceInstance.GetTracker().GetNextEffectInstanceIdAndIncrementBy(
    race::MagicSystem::IsIceWall(magicSlotInfo.type) ? obstacleInstanceCount : 1u);

  // Remember where the icicles are, to tell who actually ran into them.
  if (race::MagicSystem::IsIceWall(magicSlotInfo.type)
    && command.iceWallProperties.has_value())
  {
    const auto& placement = command.iceWallProperties->member1;
    const protocol::Vector3 icePosition{placement[0], placement[1], placement[2]};

    for (uint16_t index = 0; index < obstacleInstanceCount; ++index)
    {
      raceInstance.GetTracker().AddIceWallObstacle(
        static_cast<uint16_t>(effectInstanceId + index), icePosition);
    }
  }

  const protocol::AcCmdCRUseMagicItemOK response{
    .characterOid = command.characterOid,
    .magicItemId = magicSlotInfo.type,
    .iceWallProperties = command.iceWallProperties,
    .targetList = targetList,
    .effectInstanceId = effectInstanceId,
    .unk4 = magicSlotInfo.castingTime};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]
    {
      return response;
    });

  // Notify the other racers that this racer used their magic item.
  const protocol::AcCmdCRUseMagicItemNotify usageNotify{
    .characterOid = command.characterOid,
    .magicItemId = magicSlotInfo.type,
    .iceWallProperties = command.iceWallProperties,
    .targetList = targetList,
    .effectInstanceId = effectInstanceId,
    .unk4 = magicSlotInfo.castingTime};

  this->BroadcastExceptCharacterUid(raceInstance, usageNotify, clientContext.characterUid);

  if (magicSlotInfo.basicType == race::MagicType::Summon && not targetList.empty())
    ReserveMagicTarget(raceInstance, racer.oid, targetList.front(), effectInstanceId);

  ApplyImmediateMagicEffects(
    raceInstance,
    racer,
    magicSlotInfo,
    effectInstanceId,
    obstacleInstanceCount);

  racer.magicItem.reset();

  // Bots have no horse to injure.
  if (racer.IsBot())
    return;

  if (magicSlotInfo.basicType == race::MagicType::Booster)
    TryInjureHorse(raceInstance, clientContext.characterUid, injury::PlayEvent::Booster, true);
  else if (magicSlotInfo.basicType == race::MagicType::HotRodding)
    TryInjureHorse(raceInstance, clientContext.characterUid, injury::PlayEvent::HotRodding, true);
}

void RaceNetworkHandler::HandleUserRaceItemGet(
  const ClientId clientId,
  const protocol::AcCmdUserRaceItemGet& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);

  auto& raceInstance = GetRaceInstance(clientContext);
  auto& senderRacer = raceInstance.GetTracker().GetRacer(clientContext.characterUid);

  // Check event items first (eggs, etc.)
  const auto eventItemOid = raceInstance.GetTracker().FindEventItem(
    clientContext.characterUid,
    command.itemDeckId);

  if (eventItemOid != tracker::InvalidEntityOid)
  {
    auto& eventItem = raceInstance.GetTracker().GetEventItem(clientContext.characterUid, eventItemOid);
    const auto eggInfo = _serverInstance.GetPetRegistry().GetEggInfoByDeckId(eventItem.itemType);
    auto itemUid = data::InvalidUid;
    const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
      clientContext.characterUid);

    characterRecord.Mutable([this, &eggInfo, &itemUid](data::Character& character)
    {
      itemUid = _serverInstance.GetItemSystem().AddItem(character, eggInfo.tid, 1);
    });

    // Notify racers that invoker got the egg
    const protocol::AcCmdRCObtainEgg obtainEgg{
      .characterUid = clientContext.characterUid,
      .ItemUid = itemUid,
      .ItemTid = eggInfo.tid};
    this->Broadcast(raceInstance, obtainEgg);

    const protocol::AcCmdGameRaceItemGet itemGet{
      .characterOid = command.characterOid,
      .itemId = command.itemDeckId,
      .itemType = eventItem.itemType};
    this->Broadcast(raceInstance, itemGet);

    raceInstance.GetTracker().RemoveEventItem(clientContext.characterUid, command.itemDeckId);
    senderRacer.trackedDecks.erase(command.itemDeckId);

    return;
  }

  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.characterOid);
  if (controlledRacer == nullptr)
  {
    spdlog::warn("Client tried to perform action on behalf of different racer");
    return;
  }
  auto& racer = *controlledRacer;
  const data::Uid racerUid = raceInstance.GetTracker().GetCharacterUidByOid(command.characterOid);

  auto& items = raceInstance.GetTracker().GetItemDecks();
  const auto deckIter = items.find(command.itemDeckId);
  if (deckIter == items.end())
  {
    spdlog::warn("Client {} picked up untracked item deck {}", clientId, command.itemDeckId);
    return;
  }

  auto& deck = deckIter->second;

  const auto now = std::chrono::steady_clock::now();

  const auto deckCooldownIter = racer.deckCooldown.find(
    command.itemDeckId);

  if (deckCooldownIter != racer.deckCooldown.end()
    && deckCooldownIter->second > now)
  {
    // Picker's client predictively hid the item on collision; untrack it
    // so processItemSpawn re-broadcasts the spawn for them next tick.
    racer.trackedDecks.erase(command.itemDeckId);
    return;
  }

  // On pickup, clear the spawner cooldown for all other racers
  // so it remains available for them immediately
  for (auto& [otherUid, otherRacer] : raceInstance.GetTracker().GetRacers())
  {
    if (otherUid != racerUid)
    {
      otherRacer.deckCooldown.erase(command.itemDeckId);
    }
  }

  // Set the pickup cooldown exclusively for the collecting racer
  racer.deckCooldown[command.itemDeckId] = now + deck.respawnTime;

  Room::GameMode gameMode;
  uint16_t missionId{};
  _serverInstance.GetRoomSystem().GetRoom(
    clientContext.roomUid,
    [&gameMode, &missionId](const Room& room)
    {
      gameMode = room.GetRoomSnapshot().details.gameMode;
      missionId = room.GetRoomSnapshot().details.missionId;
    });

  uint8_t effectiveGameMode = static_cast<uint8_t>(gameMode);
  if (gameMode == Room::GameMode::Mission)
  {
    const auto missionOpt = _serverInstance.GetMissionRegistry().GetMission(missionId);
    if (not missionOpt.has_value())
    {
      throw std::runtime_error(
        std::format("Mission with id {} not found in MissionRegistry", missionId));
    }
    effectiveGameMode = missionOpt->gameMode;
  }

  const auto& gameModeInfo = _serverInstance.GetCourseRegistry().GetCourseGameModeInfo(effectiveGameMode);
  switch (static_cast<Room::GameMode>(effectiveGameMode))
  {
    // TODO: Deduplicate from StarPointGet
    case Room::GameMode::Speed:
      {
        switch (deck.currentItem)
        {
          case 101: // Gold horseshoe. Get star points until the next boost
            racer.starPointValue = std::min(((racer.starPointValue/40000)+1) * 40000, gameModeInfo.starPointsMax);
            break;
          case 102: // Silver horseshoe. Get 10k star points
            racer.starPointValue = std::min(racer.starPointValue+10000, gameModeInfo.starPointsMax);
            break;
          default:
            spdlog::warn("Player {} picked up unknown item type {}",
              clientId, deck.currentItem);
            break;
        }

        // Only send this on good/perfect starts
        protocol::AcCmdCRStarPointGetOK starPointResponse{
          .characterOid = command.characterOid,
          .starPointValue = racer.starPointValue,
          .giveMagicItem = false
        };

        _commandServer.QueueCommand<decltype(starPointResponse)>(
          clientId,
          [clientId, starPointResponse]()
          {
            return starPointResponse;
          });
      }
      break;

    // TODO: Deduplicate from RequestMagicItem
    case Room::GameMode::Magic:
    {
      uint32_t magicItem{};
      if (not racer.magicItem.has_value())
      {
        // Racer is empty handed

        // Get the item type of the picked up item (408, 409 etc)
        const uint32_t magicItemType = deck.currentItem;

        // Get the magic slot index to indicate to the racer that they
        // have the item (water shield, ice wall etc).
        magicItem = _serverInstance.GetCourseRegistry()
          .GetDeckItemInfo(magicItemType).magicSlot;

        // Get the magic item's slot info and check if it gives positional magic
        const auto& slotInfo = _serverInstance.GetMagicRegistry().GetSlotInfo(magicItem);
        if (slotInfo.givePositionalMagic != 0)
        {
          const auto& magicItemSlotInfo = race::MagicSystem::RandomMagicItem(
            _serverInstance.GetMagicRegistry(),
            raceInstance.GetTracker(),
            racerUid);
          magicItem = magicItemSlotInfo.type;
        }

        // Response with OK to the client that they have a new item in hand
        protocol::AcCmdCRRequestMagicItemOK magicItemOk{
          .characterOid = command.characterOid,
          .magicItemId = racer.magicItem.emplace(magicItem),
          .member3 = 0};
        ++racer.magicItemGeneration;

        _commandServer.QueueCommand<decltype(magicItemOk)>(
          clientId,
          [clientId, magicItemOk]()
          {
            return magicItemOk;
          });

        racer.starPointValue = 0;

        protocol::AcCmdCRStarPointGetOK starPointResponse{
          .characterOid = command.characterOid,
          .starPointValue = 0,
          .giveMagicItem = false};

        _commandServer.QueueCommand<decltype(starPointResponse)>(
          clientId,
          [starPointResponse]()
          {
            return starPointResponse;
          });

        spdlog::info(
          "Racer '{}' (uid '{}') picked up magic item {} from item deck {}",
          racer.oid,
          racerUid,
          magicItem,
          command.itemDeckId);

        if (racer.IsBot())
          ScheduleBotMagicCast(raceInstance, racerUid);
      }
      else
      {
        // Racer is already holding the item, do not replace it
        magicItem = racer.magicItem.value();
      }

      // The item was picked up, generate a new item.
      raceInstance.PickRandomItemFromDeck(deck);

      // Notify racers in the race room that the invoking racer is now
      // holding a new magic item
      const protocol::AcCmdCRRequestMagicItemNotify notify{
        .magicItemId = magicItem,
        .characterOid = command.characterOid,};

      // Prevent self broadcast,
      // this prevents the double pickup UI bug for the invoker)
      this->BroadcastExceptCharacterUid(
        raceInstance,
        notify,
        clientContext.characterUid);

      break;
    }
  }

  // Notify all clients in the room that this item has been picked up
  const protocol::AcCmdGameRaceItemGet get{
    .characterOid = command.characterOid,
    .itemId = command.itemDeckId,
    .itemType = deck.currentItem,
  };
  this->Broadcast(raceInstance, get);

  // Erase the item from item instances of each client.
  for (auto& raceRacer : raceInstance.GetTracker().GetRacers() | std::views::values)
  {
    raceRacer.trackedDecks.erase(deck.oid);
  }
  raceInstance.RespawnItemDeckForObservers(deck.oid);
}

// Magic Targeting System Implementation for Bolt
void RaceNetworkHandler::HandleStartMagicTarget(
  const ClientId clientId,
  const protocol::AcCmdCRStartMagicTarget& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  // Either side may be this client's own racer or a bot it simulates.
  if (FindControlledRacer(raceInstance, clientContext, command.casterOid) == nullptr
    && FindControlledRacer(raceInstance, clientContext, command.targetOid) == nullptr)
  {
    spdlog::warn("Racer OID mismatch in HandleStartMagicTarget");
    return;
  }

  auto& racers = raceInstance.GetTracker().GetRacers();
  const auto targetIter = race::MagicSystem::FindRacerByOid(racers, command.targetOid);
  if (targetIter == racers.end())
  {
    spdlog::warn("Target OID {} not found in HandleStartMagicTarget", command.targetOid);
    return;
  }

  auto& targetRacer = targetIter->second;

  if (targetRacer.pendingMagicTarget.has_value()
    && targetRacer.pendingMagicTarget->started
    && targetRacer.pendingMagicTarget->effectInstanceId == command.effectInstanceId)
  {
    return;
  }

  const bool isReservedForThisDragon = targetRacer.pendingMagicTarget.has_value()
    && not targetRacer.pendingMagicTarget->started
    && targetRacer.pendingMagicTarget->effectInstanceId == command.effectInstanceId;

  if ((targetRacer.pendingMagicTarget.has_value() && not isReservedForThisDragon)
    || race::MagicSystem::IsDowned(targetRacer))
  {
    if (isReservedForThisDragon)
      targetRacer.pendingMagicTarget.reset();

    const protocol::AcCmdRCRemoveMagicTarget removeMagicTarget{
      .effectInstanceId = command.effectInstanceId,
      .casterOid = command.casterOid,
      .targetOid = command.targetOid,
      .targetOid2 = command.targetOid2};
    this->Broadcast(raceInstance, removeMagicTarget);
    return;
  }

  const auto casterOid = isReservedForThisDragon
    ? targetRacer.pendingMagicTarget->casterOid
    : command.casterOid;

  targetRacer.dragonReceivedAt = std::chrono::steady_clock::now();
  targetRacer.pendingMagicTarget = {
    .casterOid = casterOid,
    .effectInstanceId = command.effectInstanceId,
    .started = true};
}

void RaceNetworkHandler::HandleChangeMagicTarget(
  const ClientId clientId,
  const protocol::AcCmdCRChangeMagicTarget& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  auto* const controlledRacer = FindControlledRacer(raceInstance, clientContext, command.targetOid);
  if (controlledRacer == nullptr)
  {
    spdlog::warn("Character OID mismatch in HandleChangeMagicTarget");
    return;
  }
  auto& racer = *controlledRacer;

  spdlog::info(
    "Racer '{}' (uid '{}') changed target for magic effect instance id {}, with caster {}, to target OID {} - target OID2  {}",
    racer.oid,
    clientContext.characterUid,
    command.effectInstanceId,
    command.casterOid,
    command.targetOid,
    command.targetOid2);

  if (not racer.pendingMagicTarget.has_value()
    || not racer.pendingMagicTarget->started
    || racer.pendingMagicTarget->effectInstanceId != command.effectInstanceId)
  {
    spdlog::warn("Caster does not have dragon {} in HandleChangeMagicTarget", command.effectInstanceId);

    // The client thinks it is carrying a dragon that the server does not know about.
    // Cancel so it drops the phantom, instead of leaving it stuck holding one forever.
    const protocol::AcCmdCRChangeMagicTargetCancel response{
      .effectInstanceId = command.effectInstanceId,
      .casterOid = command.casterOid,
      .targetOid = command.targetOid,
      .targetOid2 = command.targetOid2};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]
      {
        return response;
      });
    return;
  }

  // Find the target racer based on targetOid2
  auto& racers = raceInstance.GetTracker().GetRacers();
  const auto targetIter = std::ranges::find_if(
    racers,
    [&command](const auto& entry)
    {
      return entry.second.oid == command.targetOid2;
    });

  if (targetIter == racers.end())
  {
    spdlog::warn("Target OID {} not found in HandleChangeMagicTarget", command.targetOid);
    return;
  }

  auto& targetRacer = targetIter->second;

  constexpr auto DragonPassCooldown = std::chrono::milliseconds(500);
  if (std::chrono::steady_clock::now() - racer.dragonReceivedAt < DragonPassCooldown)
  {
    protocol::AcCmdCRChangeMagicTargetCancel response{
      .effectInstanceId = command.effectInstanceId,
      .casterOid = command.casterOid,
      .targetOid = command.targetOid,
      .targetOid2 = command.targetOid2
    };

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]() { return response; });
    return;
  }

  if (targetRacer.pendingMagicTarget.has_value()
    || race::MagicSystem::IsDowned(targetRacer))
  {
    // Send Cancel response
    protocol::AcCmdCRChangeMagicTargetCancel response{
      .effectInstanceId = command.effectInstanceId,
      .casterOid = command.casterOid,
      .targetOid = command.targetOid,
      .targetOid2 = command.targetOid2
    };

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]() { return response; });

    return;
  }

  targetRacer.dragonReceivedAt = std::chrono::steady_clock::now();
  targetRacer.pendingMagicTarget = racer.pendingMagicTarget;
  racer.pendingMagicTarget.reset();

  // Send OK response
  protocol::AcCmdCRChangeMagicTargetOK response{
    .effectInstanceId = command.effectInstanceId,
    .casterOid = command.casterOid,
    .targetOid = command.targetOid,
    .targetOid2 = command.targetOid2
  };
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]() { return response; });

  // Send targeting notification to the target
  const protocol::AcCmdCRChangeMagicTargetNotify targetNotify{
    .effectInstanceId = command.effectInstanceId,
    .casterOid = command.casterOid,
    .targetOid = command.targetOid,
    .targetOid2 = command.targetOid2
  };
  this->Broadcast(raceInstance, targetNotify);
}

void RaceNetworkHandler::StripHeldMagicItem(
  RaceInstance& raceInstance,
  tracker::RaceTracker::Racer& targetRacer)
{
  targetRacer.magicItem.reset();

  const protocol::AcCmdCRUseItemSlotNotify notify{
    .magicItemId = 0,
    .unk1 = 0,
    .characterOid = targetRacer.oid};
  this->Broadcast(raceInstance, notify);
}

void RaceNetworkHandler::QueueHeldMagicItemStrip(
  RaceInstance& raceInstance,
  const data::Uid targetCharacterUid,
  const uint32_t generation)
{
  constexpr auto MagicItemStripDelay = std::chrono::milliseconds(500);

  _scheduler.Queue(
    [this, roomUid = raceInstance.GetRoomUid(), targetCharacterUid, generation]
    {
      std::scoped_lock raceInstanceLock(_raceInstancesMutex);
      const auto raceInstanceIter = _raceInstances.find(roomUid);
      if (raceInstanceIter == _raceInstances.cend())
        return;
      auto& raceInstance = raceInstanceIter->second;
      if (not raceInstance.GetTracker().IsRacer(targetCharacterUid))
        return;

      auto& targetRacer = raceInstance.GetTracker().GetRacer(targetCharacterUid);
      if (not targetRacer.magicItem.has_value())
        return;

      if (targetRacer.magicItemGeneration != generation)
        return;

      StripHeldMagicItem(raceInstance, targetRacer);
    },
    Scheduler::Clock::now() + MagicItemStripDelay);
}

void RaceNetworkHandler::HandleActivateSkillEffect(
  const ClientId clientId,
  const protocol::AcCmdCRActivateSkillEffect& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);

  auto* const controlledTargetRacer = FindControlledRacer(raceInstance, clientContext, command.targetOid);
  if (controlledTargetRacer == nullptr)
  {
    spdlog::warn("Client tried to perform action on behalf of different racer");
    return;
  }
  auto& targetRacer = *controlledTargetRacer;

  spdlog::info(
    "Racer '{}' (uid '{}') requested skill effect activation (target OID {}, effectId {}, attacker OID {}, instance {})",
    targetRacer.oid,
    clientContext.characterUid,
    command.targetOid,
    command.effectId,
    command.attackerOid,
    command.effectInstanceId);

  const auto& magicRegistry = GetServerInstance().GetMagicRegistry();
  const auto* magicSlotInfo = magicRegistry.FindSlotInfoByEffectId(command.effectId);
  if (magicSlotInfo == nullptr)
  {
    spdlog::warn(
      "Racer '{}' (uid '{}') reported unknown skill effect id {}",
      targetRacer.oid,
      clientContext.characterUid,
      command.effectId);
    return;
  }

  const bool isDarkFireBurning = targetRacer.effects[race::SkillEffect::DarkFire]
    || targetRacer.effects[race::SkillEffect::DarkFireCritical];

  if (isDarkFireBurning && magicSlotInfo->criticalByDarkFire)
    magicSlotInfo = &magicRegistry.GetSlotInfo(magicSlotInfo->criticalType);

  if (race::MagicSystem::IsIceWall(magicSlotInfo->type))
  {
    const auto* icePosition = raceInstance.GetTracker().FindIceWallObstacle(
      command.effectInstanceId);
    auto* const casterBot = FindControlledRacer(raceInstance, clientContext, command.attackerOid);
    if (icePosition != nullptr
      && casterBot != nullptr
      && casterBot->IsBot()
      && not targetRacer.IsBot())
    {
      const float casterDistance = (casterBot->worldPosition - *icePosition).Length();
      const float targetDistance = (targetRacer.worldPosition - *icePosition).Length();
      if (casterDistance < targetDistance)
      {
        return;
      }
    }

    raceInstance.GetTracker().RemoveIceWallObstacle(command.effectInstanceId);

    this->Broadcast(
      raceInstance,
      protocol::AcCmdRCMagicExpire{
        .magicType = magicSlotInfo->type,
        .firstObstacleInstanceId = command.effectInstanceId,
        .obstacleInstanceCount = 1,
        .breakdown = 1});
  }

  const EffectVerdict verdict = this->ScheduleSkillEffect(
    raceInstance,
    command.attackerOid,
    command.targetOid,
    *magicSlotInfo,
    command.effectInstanceId);

  if (verdict == EffectVerdict::Applied)
  {
    if (magicSlotInfo->attackRank > 1
      && targetRacer.pendingMagicTarget
      && targetRacer.pendingMagicTarget->started)
    {
      const protocol::AcCmdRCRemoveMagicTarget removeMagicTarget{
        .effectInstanceId = targetRacer.pendingMagicTarget->effectInstanceId,
        .casterOid = targetRacer.pendingMagicTarget->casterOid,
        .targetOid = command.targetOid,
        .targetOid2 = command.targetOid};
      this->Broadcast(raceInstance, removeMagicTarget);
      targetRacer.pendingMagicTarget.reset();
    }

    // TODO:: Add a Conditional for the SystemContent that can enable/disable this behavior
    if (magicSlotInfo->removeMagic == 1 && targetRacer.magicItem.has_value()
      && not PotentialSystem::PreventsMagicItemLoss(
        GetServerInstance().GetHorseRegistry(), targetRacer.potential))
    {
      QueueHeldMagicItemStrip(
        raceInstance,
        raceInstance.GetTracker().GetCharacterUidByOid(command.targetOid),
        targetRacer.magicItemGeneration);
    }

    if (magicSlotInfo->basicType == race::MagicType::FireBall)
      GrantOnePlusOneMagicItem(raceInstance, command.attackerOid);
  }
  if (magicSlotInfo->basicType == race::MagicType::Summon)
  {
    if (targetRacer.pendingMagicTarget
      && targetRacer.pendingMagicTarget->effectInstanceId == command.effectInstanceId)
    {
      targetRacer.pendingMagicTarget.reset();
    }
    else
    {
      spdlog::warn(
        "Racer '{}' (uid '{}') reported hit of untracked dragon {}",
        targetRacer.oid,
        clientContext.characterUid,
        command.effectInstanceId);
    }
  }
}

void RaceNetworkHandler::HandleOpCmd(
  ClientId clientId,
  const protocol::AcCmdCROpCmd& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::vector<std::string> feedback;

  const auto result = GetServerInstance().GetChatSystem().ProcessChatMessage(
    clientContext.characterUid, "//" + command.command);

  if (not result.commandVerdict)
  {
    return;
  }

  // Every response sets the observer state of the client, so it has to match the current one.
  const auto observerState = GetServerInstance().GetRoomSystem().IsObserver(clientContext.characterUid)
    ? protocol::RanchCommandOpCmdOK::Observer::Enabled
    : protocol::RanchCommandOpCmdOK::Observer::Disabled;

  for (const auto& response : result.commandVerdict->result)
  {
    _commandServer.QueueCommand<protocol::RanchCommandOpCmdOK>(
      clientId,
      [response, observerState]()
      {
        return protocol::RanchCommandOpCmdOK{
          .feedback = response,
          .observerState = observerState};
      });
  }
}

void RaceNetworkHandler::HandleChangeSkillCardPresetId(
  const ClientId clientId,
  const protocol::AcCmdCRChangeSkillCardPresetID& command)
{
  if (command.setId < 0 || command.setId > 2)
  {
    // TODO: throw? return?
    // Calling client requested to change skill preset to something out of range
    // 0 < setId < 3
    return;
  }

  if (command.gamemode != protocol::GameMode::Speed && command.gamemode != protocol::GameMode::Magic)
  {
    // TODO: throw? return?
    // Gamemode can either be speed (1) or magic (2)
    return;
  }

  const auto& clientContext = GetClientContext(clientId);
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [&command](data::Character& character)
    {
      // Get skill sets by gamemode
      auto& skillSets =
        command.gamemode == protocol::GameMode::Speed ? character.skills.speed() :
        command.gamemode == protocol::GameMode::Magic ? character.skills.magic() :
        throw std::runtime_error("Invalid gamemode");
      // Set character's active skill set in the record
      skillSets.activeSetId = command.setId;
    }
  );

  // No response command
}

void RaceNetworkHandler::RemoveEffect(
  RaceInstance& raceInstance,
  tracker::RaceTracker::Racer& racer,
  uint32_t effectId)
{
  if (not race::MagicSystem::IsValidSkillEffectId(effectId))
  {
    spdlog::error("RemoveEffect: effectId {} is not usable", effectId);
    return;
  }
  racer.effects[effectId] = false;
  ++racer.effectGenerations[effectId];

  const protocol::AcCmdRCRemoveSkillEffect removeSkillEffect{
    .characterOid = racer.oid,
    .effectId = effectId,
    .targetOid = racer.oid,
    .unk1 = 0};
  this->Broadcast(raceInstance, removeSkillEffect);
}

void RaceNetworkHandler::StripEffectsOnAttack(
  RaceInstance& raceInstance,
  tracker::RaceTracker::Racer& targetRacer,
  const registry::Magic::SlotInfo& magicSlotInfo)
{
  constexpr auto SimultaneousActivationWindow = std::chrono::milliseconds(500);
  const auto now = std::chrono::steady_clock::now();

  for (const auto& slot : GetServerInstance().GetMagicRegistry().GetSlotInfoMap() | std::views::values)
  {
    // Slots that carry no real effect (e.g. positional magic) have an unusable id.
    if (not race::MagicSystem::IsValidSkillEffectId(slot.skillEffectId))
      continue;

    if (not race::MagicSystem::IsStrippedByAttack(magicSlotInfo, slot)
      || not targetRacer.effects[slot.skillEffectId])
    {
      continue;
    }

    if (now - targetRacer.effectAppliedAt[slot.skillEffectId] < SimultaneousActivationWindow)
      continue;

    RemoveEffect(raceInstance, targetRacer, slot.skillEffectId);
  }
}

void RaceNetworkHandler::DrainGauge(
  RaceInstance& raceInstance,
  const data::Uid targetCharacterUid,
  tracker::RaceTracker::Racer& targetRacer)
{
  targetRacer.starPointValue = 0;

  // The gauge is only ever reported to its own owner (or a bot's controller),
  // who may have already left.
  const auto targetClientId = FindRacerClientId(raceInstance, targetCharacterUid);

  if (not targetClientId)
    return;

  const protocol::AcCmdCRStarPointGetOK starPointResponse{
    .characterOid = targetRacer.oid,
    .starPointValue = targetRacer.starPointValue,
    .giveMagicItem = false};

  _commandServer.QueueCommand<decltype(starPointResponse)>(
    *targetClientId,
    [starPointResponse]
    {
      return starPointResponse;
    });
}

void RaceNetworkHandler::QueueEffectExpiry(
  RaceInstance& raceInstance,
  const data::Uid targetCharacterUid,
  const tracker::Oid targetOid,
  const uint32_t effectId,
  const registry::Magic::SlotInfo& magicSlotInfo,
  const uint32_t generation,
  const uint32_t effectDurationMs)
{
  _scheduler.Queue(
    [this, roomUid = raceInstance.GetRoomUid(), targetCharacterUid, targetOid, effectId, generation,
      attackRank = magicSlotInfo.attackRank]
    {
      std::scoped_lock raceInstanceLock(_raceInstancesMutex);
      const auto raceInstanceIter = _raceInstances.find(roomUid);
      if (raceInstanceIter == _raceInstances.cend())
        return;

      auto& raceInstance = raceInstanceIter->second;

      if (not raceInstance.GetTracker().IsRacer(targetCharacterUid))
        return;

      auto& racer = raceInstance.GetTracker().GetRacer(targetCharacterUid);

      // If the generation has changed, this effect was extended
      if (racer.effectGenerations[effectId] != generation)
        return;

      racer.effects[effectId] = false;
      // Only clear attackRank if a higher-rank attack hasn't replaced this one
      if (attackRank > 0 && racer.attackRank == attackRank)
        racer.attackRank = 0;

      const protocol::AcCmdRCRemoveSkillEffect removeSkillEffect{
        .characterOid = targetOid,
        .effectId = effectId,
        .targetOid = targetOid,
        .unk1 = 0};
      this->Broadcast(raceInstance, removeSkillEffect);
    },
    Scheduler::Clock::now() + std::chrono::milliseconds(effectDurationMs));
}

RaceNetworkHandler::EffectVerdict RaceNetworkHandler::ScheduleSkillEffect(
  RaceInstance& raceInstance,
  tracker::Oid attackerOid, tracker::Oid targetOid,
  const registry::Magic::SlotInfo& magicSlotInfo,
  const uint16_t effectInstanceId)
{
  auto& racers = raceInstance.GetTracker().GetRacers();

  const auto targetRacerIter = race::MagicSystem::FindRacerByOid(racers, targetOid);
  if (targetRacerIter == racers.end())
    return EffectVerdict::Failed;

  // Guard against a misconfigured skillEffectId crashing the server, or every client in
  // the room — the add/remove skill effect commands are broadcast to all of them.
  if (not race::MagicSystem::IsValidSkillEffectId(magicSlotInfo.skillEffectId))
  {
    spdlog::error(
      "ScheduleSkillEffect: magic type {} has unusable skillEffectId {} (max {})",
      magicSlotInfo.type,
      magicSlotInfo.skillEffectId,
      tracker::RaceTracker::Racer::EffectCount - 1);
    return EffectVerdict::Failed;
  }

  const data::Uid targetCharacterUid = targetRacerIter->first;
  auto& targetRacer = targetRacerIter->second;

  const auto& magicRegistry = GetServerInstance().GetMagicRegistry();

  const auto resolution = race::MagicSystem::ResolveEffect(
    magicRegistry, magicSlotInfo, targetRacer);

  const auto attackerRacerIter = race::MagicSystem::FindRacerByOid(racers, attackerOid);
  const tracker::RaceTracker::Racer* durationStatRacer = race::MagicSystem::IsTeamBuff(magicSlotInfo.type)
    ? &targetRacer
    : (attackerRacerIter != racers.end() ? &attackerRacerIter->second : nullptr);
  const uint32_t effectDurationMs = race::MagicSystem::ComputeEffectDurationMs(
    magicRegistry,
    GetServerInstance().GetHorseRegistry(),
    magicSlotInfo,
    durationStatRacer,
    targetRacer);
  // TODO: Verify if characterOid and targetOid should be the same once we have NPCs
  this->Broadcast(
    raceInstance,
    protocol::AcCmdRCAddSkillEffect{
      .characterOid = targetOid,
      .effectId = resolution.effectId,
      .targetOid = targetOid,
      .attackerOid = attackerOid,
      .unk2 = effectInstanceId,
      .unk3 = resolution.isDuplicated ? 1u : 0u,
      .shieldEffect = protocol::AcCmdRCAddSkillEffect::ShieldEffect{
        .unk0 = resolution.shieldBlocks ? 2u : 0u,
        .unk1 = 0},
      .boostEffectMs = effectDurationMs});

  if (resolution.shieldBlocks)
    return EffectVerdict::Shielded;

  if (resolution.isDuplicated)
    return EffectVerdict::Duplicated;

  targetRacer.effects[resolution.effectId] = true;
  targetRacer.effectAppliedAt[resolution.effectId] = std::chrono::steady_clock::now();
  const uint32_t generation = ++targetRacer.effectGenerations[resolution.effectId];
  if (magicSlotInfo.attackRank > 0)
    targetRacer.attackRank = magicSlotInfo.attackRank;

  const bool isAttack = magicSlotInfo.attackValue > 0;
  if (isAttack)
  {
    StripEffectsOnAttack(raceInstance, targetRacer, magicSlotInfo);

    if (race::MagicSystem::DrainsGaugeOnHit(magicSlotInfo))
      DrainGauge(raceInstance, targetCharacterUid, targetRacer);
  }

  QueueEffectExpiry(
    raceInstance,
    targetCharacterUid,
    targetOid,
    resolution.effectId,
    magicSlotInfo,
    generation,
    effectDurationMs);

  return EffectVerdict::Applied;
}

void RaceNetworkHandler::HandleInviteUser(
  ClientId clientId,
  const protocol::AcCmdCRInviteUser& command)
{
  const auto& clientContext = GetClientContext(clientId);

  protocol::AcCmdCRInviteUserCancel cancel{};
  cancel.recipientCharacterUid = command.recipientCharacterUid;
  cancel.recipientCharacterName = command.recipientCharacterName;

  // Check if character by that uid is online
  const auto clientOpt = GetServerInstance().GetMessengerDirector().GetClientByCharacterUid(
    command.recipientCharacterUid);
  if (not clientOpt.has_value())
  {
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Check if there's a name mismatch
  // TODO: this could benefit from caching the character name within the messenger client context
  bool isNameMatch{false};
  GetServerInstance().GetDataDirector().GetCharacter(command.recipientCharacterUid).Immutable(
    [&isNameMatch, recipientCharacterName = command.recipientCharacterName](const data::Character& character)
    {
      isNameMatch = character.name() == recipientCharacterName;
    });

  if (not isNameMatch)
  {
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Race director invites are generally more relaxed, you can invite characters that are in
  // either a ranch or race waiting room

  // Sanity check if character can be invited (is away, online or in waiting room)
  const auto& recipientStatus = clientOpt.value().clientContext.presence.status;
  bool canInvite = recipientStatus == protocol::Status::Away or
    recipientStatus == protocol::Status::Online or
    recipientStatus == protocol::Status::WaitingRoom;

  if (not canInvite)
  {
    // Cannot invite character
    spdlog::warn("Character '{}', which is in a race waiting room, tried to invite character '{}' who is not in an invitable state",
      clientContext.characterUid,
      command.recipientCharacterUid);
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  protocol::AcCmdCRInviteUserOK response{};
  response.recipientCharacterUid = command.recipientCharacterUid;
  response.recipientCharacterName = command.recipientCharacterName;

  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });
}

void RaceNetworkHandler::HandleRequestUser(
  const ClientId clientId,
  const protocol::AcCmdCRRequestUser& command)
{
  const auto& clientContext = GetClientContext(clientId);

  const auto& invokerCharacterUid = clientContext.characterUid;

  const auto invokerRecord = _serverInstance.GetDataDirector().GetCharacter(invokerCharacterUid);
  if (not invokerRecord)
    return;

  bool isAdmin = false;
  std::string invokerCharacterName{};
  invokerRecord.Immutable([&isAdmin, &invokerCharacterName](const data::Character& character)
    {

      isAdmin = character.role() != data::Character::Role::User;
      invokerCharacterName = character.name();
    });
  const auto& userName = clientContext.userName;

  if (not isAdmin)
  {
    spdlog::warn("User '{}'('{}'), which is not an admin, tried to summon character '{}'",
      userName,
      invokerCharacterName,
      command.characterName);
    return;
  }

  protocol::AcCmdCRRequestUserCancel cancel{};
  cancel.force= command.force;
  cancel.characterName = command.characterName;
  cancel.roomUid = command.roomUid;
  cancel.ranchUid = command.ranchUid;

  const data::Uid characterUid = GetServerInstance()
    .GetDataDirector()
    .GetDataSource()
    .RetrieveCharacterUidByName(command.characterName);

  if (characterUid == data::InvalidUid)
  {
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  try
  {
    const auto clientOpt = GetServerInstance()
      .GetLobbyDirector().GetUserByCharacterUid(characterUid);
  }
  catch (const std::exception&)
  {
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  GetServerInstance().GetRaceDirector().NotifySummonCharacter(
    characterUid,
    command.force,
    command.characterName,
    command.roomUid,
    command.ranchUid);

  GetServerInstance().GetRanchDirector().SummonCharacter(
    characterUid,
    command.force,
    command.characterName,
    command.roomUid,
    command.ranchUid);

  protocol::AcCmdCRRequestUserOK response{
    {
      .force= command.force,
      .characterName = command.characterName,
      .roomUid = command.roomUid,
      .ranchUid = command.ranchUid,}};


  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });
}

void RaceNetworkHandler::HandleKickUser(
  ClientId clientId,
  const protocol::AcCmdCRKick& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::unique_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext, false);

  std::string kickerCharacterName;
  _serverInstance.GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&kickerCharacterName](const data::Character& character)
    {
      kickerCharacterName = character.name();
    });

  std::string targetCharacterName;
  _serverInstance.GetDataDirector().GetCharacter(command.characterUid).Immutable(
    [&targetCharacterName](const data::Character& character)
    {
      targetCharacterName = character.name();
    });

  const auto& kickerUserName = clientContext.userName;
  const auto targetUserName = GetClientContextByCharacterUid(command.characterUid).userName;

  // Only the room master may kick players.
  data::Uid roomMasterUid{data::InvalidUid};
  raceInstance.GetRoom([&roomMasterUid](Room& room)
  {
    roomMasterUid = room.GetRoomDetails().masterUid;
  });

  if (clientContext.characterUid != roomMasterUid)
  {
    spdlog::warn(
      "Player {} ({}) tried to kick Player {} ({}) but is not the room master.",
      kickerUserName,
      kickerCharacterName,
      targetUserName,
      targetCharacterName);
    return;
  }

  // Prevent self-kick.
  if (command.characterUid == clientContext.characterUid)
  {
    spdlog::warn(
      "Player {} ({}) tried to kick themselves.",
      kickerUserName,
      kickerCharacterName);
    return;
  }

  // Verify the target character is actually in this room.
  bool isTargetInRoom{false};
  raceInstance.GetRoom(
    [&isTargetInRoom, targetCharacterUid = command.characterUid](const Room& room)
    {
      isTargetInRoom = room.GetPlayers().contains(targetCharacterUid);
    });

  if (!isTargetInRoom)
  {
    spdlog::warn(
      "Player {} ({}) tried to kick Player {} ({}) who is not in the room.",
      kickerUserName,
      kickerCharacterName,
      targetUserName,
      targetCharacterName);
    return;
  }

  // GameMasters (role 2) cannot be kicked.
  bool targetIsGameMaster = false;
  _serverInstance.GetDataDirector().GetCharacter(command.characterUid).Immutable(
    [&targetIsGameMaster](const data::Character& character)
    {
      targetIsGameMaster = character.role() == data::Character::Role::GameMaster;
    });

  if (targetIsGameMaster)
  {
    spdlog::info(
      "Player {} ({}) tried to kick Player {} ({}) who is a GameMaster.",
      kickerUserName,
      kickerCharacterName,
      targetUserName,
      targetCharacterName);
    return;
  }

  // Retrieve the clientId of the targeted player (IMPORTANT)
  ClientId targetClientId{};
  try
  {
    targetClientId = GetClientIdByCharacterUid(command.characterUid);
  }
  catch (const std::exception& ex)
  {
    spdlog::warn(
      "Player {} ({}) tried to kick Player {} ({}) but no active client was found: {}",
      kickerUserName,
      kickerCharacterName,
      targetUserName,
      targetCharacterName,
      ex.what());
    return;
  }

  spdlog::info(
    "Player {} ({}) kicked Player {} ({}) from [Room {}].",
    kickerUserName,
    kickerCharacterName,
    targetUserName,
    targetCharacterName,
    clientContext.roomUid);

  // Broadcast the kick notification to all clients in the room.
  const protocol::AcCmdCRKickNotify notify{
    .characterUid = command.characterUid};
  this->Broadcast(raceInstance, notify);

  lock.unlock();
  HandleLeaveRoom(targetClientId);
}

//! Handles team gauge-related logic, including speed and theoretically guild battles.
//! Primary logic reference: `TeamSpurGaugeInfo` in libconfig
void RaceNetworkHandler::HandleTeamGauge(const ClientId clientId)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& parameters = raceInstance.GetParameters();

  // If race teammode is not team then we are done here.
  // This is necessary to ensure no team-related logic is handled when spur logic is handled.
  // Sanity check for speed gamemode
  bool isTeamMode = parameters.teamMode == protocol::TeamMode::Team;
  bool isSpeedGameMode = parameters.gameMode == protocol::GameMode::Speed;
  if (not isTeamMode or not isSpeedGameMode)
    return;

  auto& racer = raceInstance.GetTracker().GetRacer(
    clientContext.characterUid);

  auto& blueTeam = raceInstance.GetTracker().blueTeam;
  auto& redTeam = raceInstance.GetTracker().redTeam;
  auto& team =
    racer.team == tracker::RaceTracker::Racer::Team::Red ? redTeam :
    racer.team == tracker::RaceTracker::Racer::Team::Blue ? blueTeam :
    throw std::runtime_error(
      std::format(
        "Racer character uid {} is on unrecognised team {}",
        clientContext.characterUid,
        static_cast<uint32_t>(racer.team)));

  // If the invoker's team gauge is locked (beaten by opposing team's spur), reject gauge fill.
  if (team.gaugeLocked)
    return;

  // Get team size from the racer tracker (immutable for the race duration).
  // Use the max of the two team sizes to handle potentially unbalanced teams.
  uint32_t redTeamCount = 0;
  uint32_t blueTeamCount = 0;
  for (const auto& _ : raceInstance.GetTracker().GetRacers() | std::views::values)
  {
    if (_.team == tracker::RaceTracker::Racer::Team::Red)
      ++redTeamCount;
    else if (_.team == tracker::RaceTracker::Racer::Team::Blue)
      ++blueTeamCount;
  }
  const auto teamSize = std::max(redTeamCount, blueTeamCount);

  // Fetch team spur info for the current team size
  const auto& spurGaugeInfo = GetServerInstance().GetSpeedRegistry().GetTeamSpurGaugeInfo(teamSize);

  // Check boost combo timing (GoodTiming)
  const auto now = std::chrono::steady_clock::now();
  const auto timeSinceLastBoost = std::chrono::duration_cast<std::chrono::milliseconds>(
    now - team.lastBoostTimePoint);
  if (timeSinceLastBoost <= std::chrono::milliseconds(spurGaugeInfo.goodTiming))
  {
    team.boostCount += 1;
  }
  else
  {
    team.boostCount = 1;
  }
  team.lastBoostTimePoint = now;

  const float maxPoints = spurGaugeInfo.teamSpurMax;
  const float winConsumeRate = spurGaugeInfo.winTeamSpurConsumeRate;
  const float loseConsumeRate = spurGaugeInfo.loseTeamSpurConsumeRate;

  const uint32_t boostIndex = team.boostCount - 1;

  // Fill rate calculation based on boost count
  const auto fillRateIndex = std::min(
    boostIndex,
    static_cast<uint32_t>(spurGaugeInfo.fillRates.size() - 1));
  const float markerSpeed = spurGaugeInfo.fillRates[fillRateIndex];

  // Points per boost calculation based on boost count
  const auto pointIndex = std::min(
    boostIndex,
    static_cast<uint32_t>(spurGaugeInfo.points.size() - 1));
  const float pointsGained = spurGaugeInfo.points[pointIndex];

  protocol::AcCmdRCTeamSpurGauge spur{
    .team = racer.team,
    .markerSpeed = markerSpeed,
    .unk5 = 0
  };

  auto& blueTeamPoints = blueTeam.points;
  auto& redTeamPoints = redTeam.points;
  auto& teamPoints =
    racer.team == tracker::RaceTracker::Racer::Team::Red ? redTeamPoints :
    racer.team == tracker::RaceTracker::Racer::Team::Blue ? blueTeamPoints :
    throw std::runtime_error(
      std::format(
        "Racer character uid {} is on unrecognised team {}",
        clientContext.characterUid,
        static_cast<uint32_t>(racer.team)));

  spur.currentPoints = teamPoints;
  teamPoints = std::min(
    maxPoints,
    teamPoints + pointsGained);
  spur.newPoints = teamPoints;

  // If any of the teams got max points to spur, reset points and broadcast team spur
  bool isTeamRed = racer.team == tracker::RaceTracker::Racer::Team::Red;
  bool isTeamBlue = racer.team == tracker::RaceTracker::Racer::Team::Blue;

  // Can invoker's team spur
  bool isTeamSpur = false;
  // Check if either red or blue team points have hit max
  if (redTeamPoints >= maxPoints or blueTeamPoints >= maxPoints)
  {
    // If any (red or blue) team can spur.
    // Team check is added for additional validation.
    isTeamSpur = (isTeamRed and redTeamPoints >= maxPoints) or
      (isTeamBlue and blueTeamPoints >= maxPoints);

    // Reset points
    redTeamPoints = 0.0f;
    blueTeamPoints = 0.0f;
  }

  // If any of the teams can spur, schedule a spur/reset event.
  if (isTeamSpur)
  {
    // Reset team boost counters and combo timings
    redTeam.boostCount = 0;
    blueTeam.boostCount = 0;
    redTeam.lastBoostTimePoint = std::chrono::steady_clock::time_point::min();
    blueTeam.lastBoostTimePoint = std::chrono::steady_clock::time_point::min();

    // Lock the spurring team's gauge so it cannot fill during the spur.
    auto& spurringTeamInfo =
      racer.team == tracker::RaceTracker::Racer::Team::Red ? redTeam :
      racer.team == tracker::RaceTracker::Racer::Team::Blue ? blueTeam :
      throw std::runtime_error(
        std::format(
          "Unrecognised racer team '{}'",
          static_cast<uint32_t>(racer.team)));
    spurringTeamInfo.gaugeLocked = true;

    // When to begin the spur/reset event.
    const auto spurStartDelay = std::chrono::milliseconds(spurGaugeInfo.reduceWaitTime);

    _scheduler.Queue(
      [this, roomUid = raceInstance.GetRoomUid(), &racer, &spurringTeamInfo, maxPoints, winConsumeRate, loseConsumeRate]()
      {
        std::scoped_lock lock(_raceInstancesMutex);
        const auto raceInstanceIter = _raceInstances.find(roomUid);;
        if (raceInstanceIter == _raceInstances.cend())
          return;

        const auto& raceInstance = raceInstanceIter->second;

        // Reset boost gauge for the team that lost it.
        protocol::AcCmdRCTeamSpurGauge beatenSpur{
          .team =
            // This red/blue swap is intentional, if team A wins, team B is punished and reset.
            racer.team == tracker::RaceTracker::Racer::Team::Red ? tracker::RaceTracker::Racer::Team::Blue :
            racer.team == tracker::RaceTracker::Racer::Team::Blue ? tracker::RaceTracker::Racer::Team::Red :
            throw std::runtime_error(
              std::format(
                "Unrecognised racer team '{}'",
                static_cast<uint32_t>(racer.team))),
          .currentPoints = 0.0f,
          .newPoints = 0.0f,
          .markerSpeed = loseConsumeRate,
          .unk5 = 3 // Reset gauge and markers.
        };

        // Trigger spur for the team that has won it.
        protocol::AcCmdRCTeamSpurGauge successfulSpur{
          .team = racer.team,
          .currentPoints = maxPoints,
          .newPoints = 0.0f,
          .markerSpeed = winConsumeRate,
          .unk5 = 0
        };

        // Spur duration = maxPoints / abs(winConsumeRate)
        const float spurDurationSeconds =
          winConsumeRate != 0.0f ? (maxPoints / std::abs(winConsumeRate)) : 10.0f;

        // Schedule unlock of the spurring team's gauge after the spur completes.
        _scheduler.Queue(
          [&spurringTeamInfo]()
          {
            spurringTeamInfo.gaugeLocked = false;
          },
          Scheduler::Clock::now() + std::chrono::milliseconds(
            static_cast<int64_t>(spurDurationSeconds * 1000)));

        // Broadcast losing team's gauge status
        this->Broadcast(raceInstance, beatenSpur);
        // Broadcast winning team's gauge status
        this->Broadcast(raceInstance, successfulSpur);
      },
      Scheduler::Clock::now() + spurStartDelay);
  }

  // Broadcast invoker's team gauge status
  this->Broadcast(raceInstance, spur);
}

void RaceNetworkHandler::HandleTriggerizeAct(
  ClientId clientId,
  const protocol::AcCmdCRTriggerizeAct& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::scoped_lock lock(_raceInstancesMutex);
  auto& raceInstance = GetRaceInstance(clientContext);
  const auto& parameters = raceInstance.GetParameters();

  const bool isSpeedGameMode = parameters.gameMode == protocol::GameMode::Speed;

  const auto& mapBlockInfo = _serverInstance.GetCourseRegistry()
    .GetMapBlockInfo(
      raceInstance.GetMapBlockId());

  const bool isAdvMap = mapBlockInfo.trainingFee > 0;

  // The racer is neither in a speed mode or adv map
  if (not isSpeedGameMode or not isAdvMap)
  {
    spdlog::warn("Character '{}' tried to trigger an interactive object but is not in a speed adv map race.",
      clientContext.characterUid);
    return;
  }

  // TODO: check if the object ID is within range
  // TODO: check if the event ID is valid

  const protocol::AcCmdCRTriggerizeAct response{
    .unk0 = 1, // Setting this to either 1 or 2 satisfies the conditional in the handler
    .unk1 = command.unk1,
    .unk2 = command.unk2};
  this->BroadcastExceptCharacterUid(raceInstance, response, clientContext.characterUid);
}

void RaceNetworkHandler::HandleGameCreateClientItem(
  ClientId clientId,
  const protocol::AcCmdCRGameCreateClientItem& command)
{
  spdlog::debug(
    "AcCmdCRGameCreateClientItem: {} {} [{}, {}, {}] [{}, {}, {}, {}]",
    command.someonesOid,
    command.unk1,
    command.position.x, command.position.y, command.position.z,
    command.unk3[0], command.unk3[1], command.unk3[2], command.unk3[3]);

  if (command.unk1 != 0)
    // Only egg spawning (unk1 == 0) is implemented
    throw new std::runtime_error("AcCmdCRGameCreateClientItem::unk1 != 0, other case not implemented");

  const auto& clientContext = GetClientContext(clientId);
  auto& raceInstance = GetRaceInstance(clientContext);

  // Get region for this map.
  const auto& mapBlockInfo = _serverInstance.GetCourseRegistry().GetMapBlockInfo(
    raceInstance.GetMapBlockId());
  const auto regionEggs = _serverInstance.GetPetRegistry().GetEggsByRegion(mapBlockInfo.region);
  if (regionEggs.empty())
    return;

  // Weighted random selection using ObtainRatio (owned eggs still included in weight pool).
  std::vector<uint32_t> weights;
  weights.reserve(regionEggs.size());
  for (const auto& egg : regionEggs)
    weights.push_back(egg.obtainRatio);

  std::discrete_distribution<size_t> dist(weights.begin(), weights.end());
  const auto& selectedEgg = regionEggs[dist(server::util::GetRandomEngine())];

  // Check if the player already owns this egg.
  bool alreadyOwned = false;
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);
  characterRecord.Immutable([&](const data::Character& character)
  {
    alreadyOwned = _serverInstance.GetItemSystem().HasItem(character, selectedEgg.tid);
  });

  // If player already owns the egg, do nothing.
  if (alreadyOwned)
    return;

  // Add to per-racer event item tracker regardless of ownership.
  auto& item = raceInstance.GetTracker().AddEventItem(clientContext.characterUid);
  item.position = command.position;
  item.itemType = selectedEgg.deckItemId;
}

void RaceNetworkHandler::HandleMissionEvent(
  ClientId clientId,
  const protocol::AcCmdRCMissionEvent& command)
{
  static const auto& saveMissionRecord = [this](data::Uid characterUid, uint16_t missionId)
  {
    const data::Character::Mission mission{
      .id = missionId,
      .progress = {
        data::Character::Mission::Progress{
          .id = 2,
          .value = 1}}};

    // Save to character record
    GetServerInstance().GetDataDirector().GetCharacter(characterUid).Mutable(
      [&mission](data::Character& character)
      {
        const auto& [missionIter, inserted] = character.missions().try_emplace(
          mission.id,
          mission);
      });

    // Notify character
    protocol::Mission protocolMission{};
    protocol::BuildProtocolMission(protocolMission, mission);
    GetServerInstance().GetLobbyDirector().NotifyMissionRecordUpdate(
      characterUid,
      protocolMission);
  };

  const auto& clientContext = GetClientContext(clientId);
  auto& raceInstance = GetRaceInstance(clientContext);
  auto& parameters = raceInstance.GetParameters();

  // TODO: create a mission manager/system (MissionRaceInstance?)

  using MissionEvent = protocol::AcCmdRCMissionEvent::MissionEvent;
  using MissionEventValue = protocol::AcCmdRCMissionEvent::MissionEventValue;
  switch (command.event)
  {
    case MissionEvent::EVENT_RECORD:
    {
      // Check for expected mission record values
      if (command.val1 != 0 or command.val2 != 9999990)
        return;

      // Mission completed, record into character's missions
      saveMissionRecord(clientContext.characterUid, parameters.missionId);

      break;
    }
    case MissionEvent::EVENT_SCRIPT:
    {
      // val1 is the mission event type
      switch (static_cast<MissionEventValue>(command.val1))
      {
        case MissionEventValue::CS_EVENT_MISSION_GO_NEXT:
        {
          // Client sends next missionId in val2
          const uint16_t nextMissionId = static_cast<uint16_t>(command.val2);

          // Get current mission record and find next mission, if any
          const auto& missionRecord = GetServerInstance().GetMissionRegistry().GetMission(
            nextMissionId);
          if (not missionRecord.has_value() or missionRecord->id != nextMissionId)
            return;

          // Update parameters
          parameters.missionId = missionRecord->id;
          parameters.mapBlockId = missionRecord->mapId;

          // Update room values
          raceInstance.GetRoom([&missionRecord](Room& room)
          {
            auto& details = room.GetRoomDetails();
            details.missionId = missionRecord->id;
            details.courseId = missionRecord->mapId;
          });

          spdlog::info("Advanced room {} to next mission ID {} (map ID {})",
            raceInstance.GetRoomUid(),
            parameters.missionId,
            parameters.mapBlockId);
          break;
        }
        default:
        {
          break;
        }
      }
    }
    default:
    {
      break;
    }
  }
}

void RaceNetworkHandler::HandleRestartRace(
  ClientId clientId,
  const protocol::AcCmdCRRestartRace&)
{
  [[maybe_unused]] const auto& clientContext = GetClientContext(clientId);

  HandleStartRace(clientId, protocol::AcCmdCRStartRace{});
}

} // namespace server
