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

#include "server/ranch/RanchDirector.hpp"

#include "server/ServerInstance.hpp"
#include "server/ranch/Town.hpp"
#include "server/system/ItemSystem.hpp"

#include <libserver/data/helper/ProtocolHelper.hpp>
#include <libserver/network/command/proto/relay/RelayMessageDefinitions.hpp>
#include <libserver/util/Locale.hpp>
#include <libserver/util/Util.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <ctime>
#include <ranges>
#include <unordered_set>

#include <spdlog/spdlog.h>

namespace server
{

namespace
{

constexpr size_t MaxRanchHorseCount = 10;
constexpr size_t MaxRanchCharacterCount = 20;
constexpr size_t MaxRanchHousingCount = 13;

//! The item template ID of the instant grow-up item,
//! which matures a foal into an adult horse.
constexpr data::Tid InstantGrowUpItemTid = 43001;

//! How often the foal maturity sweep runs while players are on their ranch.
constexpr auto FoalMaturityCheckInterval = std::chrono::seconds(60);

//! How many times a deferred ranch entry is retried while waiting for horse
//! records to load before giving up and cancelling the entry.
constexpr uint32_t MaxEnterRanchDeferAttempts = 2;
constexpr uint32_t MaxTryBreedingDeferAttempts = 4;

BreedingMarket::SnapshotOrder ConvertProtocolStallionOrderToSnapshotOrder(
  const protocol::AcCmdCRSearchStallion::StallionOrder order)
{
  switch (order)
  {
    case protocol::AcCmdCRSearchStallion::StallionOrder::LineageDescending:
      return BreedingMarket::SnapshotOrder::LineageDescending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::TimeLeftDescending:
      return BreedingMarket::SnapshotOrder::TimeLeftDescending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::FeeDescending:
      return BreedingMarket::SnapshotOrder::FeeDescending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::PregnancyChanceAscending:
      return BreedingMarket::SnapshotOrder::PregnancyChanceAscending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::PregnancyChanceDescending:
      return BreedingMarket::SnapshotOrder::PregnancyChanceDescending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::FeeAscending:
      return BreedingMarket::SnapshotOrder::FeeAscending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::TimeLeftAscending:
      return BreedingMarket::SnapshotOrder::TimeLeftAscending;
    case protocol::AcCmdCRSearchStallion::StallionOrder::LineageAscending:
      return BreedingMarket::SnapshotOrder::LineageAscending;
    default:
      // todo: what should the default be?
      return BreedingMarket::SnapshotOrder::TimeLeftDescending;
  }
}

BreedingMarket::SnapshotFilter::Stat ConvertProtocolStallionStatToSnapshotStat(
  const protocol::AcCmdCRSearchStallion::Stat stat)
{
  switch (stat)
  {
    case protocol::AcCmdCRSearchStallion::Stat::Agility:
      return BreedingMarket::SnapshotFilter::Stat::Agility;
    case protocol::AcCmdCRSearchStallion::Stat::Ambition:
      return BreedingMarket::SnapshotFilter::Stat::Ambition;
    case protocol::AcCmdCRSearchStallion::Stat::Rush:
      return BreedingMarket::SnapshotFilter::Stat::Rush;
    case protocol::AcCmdCRSearchStallion::Stat::Endurance:
      return BreedingMarket::SnapshotFilter::Stat::Endurance;
    case protocol::AcCmdCRSearchStallion::Stat::Courage:
      return BreedingMarket::SnapshotFilter::Stat::Courage;
    case protocol::AcCmdCRSearchStallion::Stat::None:
    default:
      return BreedingMarket::SnapshotFilter::Stat::None;
  }
}

bool IsValidRanchCmdAction(
  const protocol::AcCmdCRRanchCmdAction& command,
  const tracker::Oid characterOid)
{
  using protocol::relay::RelayCommandId;

  uint16_t oid{};
  size_t bodySize = sizeof(oid);
  std::array<float, 16> matrix{};

  switch (static_cast<RelayCommandId>(command.actionId))
  {
    case RelayCommandId::NetSetState:
      bodySize += sizeof(uint64_t);
      break;
    case RelayCommandId::NetSetLayerAnimation:
      bodySize += sizeof(uint16_t);
      break;
    case RelayCommandId::ResetPosOther:
      bodySize += sizeof(matrix);
      break;
    default:
      return false;
  }

  if (command.body.size() != bodySize)
    return false;

  std::memcpy(&oid, command.body.data(), sizeof(oid));
  if (oid != characterOid)
    return false;

  if (static_cast<RelayCommandId>(command.actionId) == RelayCommandId::ResetPosOther)
  {
    std::memcpy(matrix.data(), command.body.data() + sizeof(oid), sizeof(matrix));
    return std::ranges::all_of(matrix, [](const float value)
    {
      return std::isfinite(value);
    });
  }

  return true;
}

} // namespace anon

RanchDirector::RanchDirector(ServerInstance& serverInstance)
  : _serverInstance(serverInstance)
  , _commandServer(*this)
  , _breedingMarket(serverInstance)
  , _mountFamilyTreeDeferrer([this](const network::ClientId clientId, const protocol::AcCmdCRMountFamilyTree& command)
  {
    HandleMountFamilyTree(clientId, command);
  })
  , _enterRanchDeferrer([this](const network::ClientId clientId, const protocol::AcCmdCREnterRanch& command)
  {
    // The deferrer erases the command after each tick, so re-queue it here to
    // keep retrying until the required horse records have loaded. Give up after
    // a few attempts and cancel the entry so the client isn't stuck forever.
    const bool deferAgain = HandleEnterRanch(clientId, command);
    auto& clientContext = GetClientContext(clientId, false);

    if (not deferAgain)
    {
      clientContext.enterRanchDeferAttempts = 0;
      return;
    }

    if (++clientContext.enterRanchDeferAttempts >= MaxEnterRanchDeferAttempts)
    {
      clientContext.enterRanchDeferAttempts = 0;

      spdlog::warn(
        "Ranch entry for client {} gave up after {} deferred attempts; horse records unavailable",
        clientId,
        MaxEnterRanchDeferAttempts);

      protocol::RanchCommandEnterRanchCancel cancel{};
      _commandServer.QueueCommand<decltype(cancel)>(
        clientId,
        [cancel]()
        {
          return cancel;
        });
      return;
    }

    _enterRanchDeferrer.Defer(clientId, command);
  })
  , _tryBreedingDeferrer([this](const network::ClientId clientId, const protocol::AcCmdCRTryBreeding& command)
  {
    if (HandleTryBreeding(clientId, command))
      _tryBreedingDeferrer.Defer(clientId, command);
  })
{
  _commandServer.RegisterCommandHandler<protocol::AcCmdCREnterRanch>(
    [this](ClientId clientId, const auto& message)
    {
      if (HandleEnterRanch(clientId, message))
        _enterRanchDeferrer.Defer(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRLeaveRanch>(
    [this](ClientId clientId, const auto&)
    {
      HandleRanchLeave(clientId);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRanchChat>(
    [this](ClientId clientId, const auto& command)
    {
      HandleChat(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRanchSnapshot>(
    [this](ClientId clientId, const auto& message)
    {
      HandleSnapshot(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCREnterBreedingMarket>(
    [this](ClientId clientId, auto& command)
    {
      HandleEnterBreedingMarket(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRSearchStallion>(
    [this](ClientId clientId, auto& command)
    {
      HandleSearchStallion(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRegisterStallion>(
    [this](ClientId clientId, auto& command)
    {
      HandleRegisterStallion(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUnregisterStallion>(
    [this](ClientId clientId, auto& command)
    {
      HandleUnregisterStallion(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUnregisterStallionEstimateInfo>(
    [this](ClientId clientId, auto& command)
    {
      HandleUnregisterStallionEstimateInfo(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRCheckStallionCharge>(
    [this](ClientId clientId, auto& command)
    {
      HandleCheckStallionCharge(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRStatusPointApply>(
    [this](ClientId clientId, auto& command)
    {
      HandleStatusPointApply(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRTryBreeding>(
    [this](ClientId clientId, auto& command)
    {
      if (HandleTryBreeding(clientId, command))
        _tryBreedingDeferrer.Defer(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingAbandon>(
    [this](ClientId clientId, auto& command)
    {
      HandleBreedingAbandon(clientId, command);
    });

  // AcCmdCLRequestFestivalResult

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingWishlist>(
    [this](ClientId clientId, auto& command)
    {
      HandleBreedingWishlist(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingFailureCard>(
    [this](ClientId clientId, auto& command)
    {
      HandleBreedingFailureCard(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingFailureCardChoose>(
    [this](ClientId clientId, auto& command)
    {
      HandleBreedingFailureCardChoose(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRanchCmdAction>(
    [this](ClientId clientId, const auto& message)
    {
      HandleCmdAction(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandRanchStuff>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRanchStuff(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandUpdateBusyState>(
    [this](ClientId clientId, auto& command)
    {
      HandleUpdateBusyState(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUpdateMountNickname>(
    [this](ClientId clientId, auto& command)
    {
      HandleUpdateMountNickname(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestStorage>(
    [this](ClientId clientId, auto& command)
    {
      HandleRequestStorage(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRGetItemFromStorage>(
    [this](ClientId clientId, auto& command)
    {
      HandleGetItemFromStorage(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRWearEquipment>(
    [this](ClientId clientId, auto& command)
    {
      HandleWearEquipment(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRemoveEquipment>(
    [this](ClientId clientId, auto& command)
    {
      HandleRemoveEquipment(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUseItem>(
    [this](ClientId clientId, auto& command)
    {
      HandleUseItem(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandCreateGuild>(
    [this](ClientId clientId, auto& command)
    {
      HandleCreateGuild(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandRequestGuildInfo>(
    [this](ClientId clientId, auto& command)
    {
      HandleRequestGuildInfo(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUpdatePet>(
    [this](ClientId clientId, auto& command)
    {
      HandleUpdatePet(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandUserPetInfos>(
    [this](ClientId clientId, auto& command)
    {
      HandleUserPetInfos(clientId, command);
    });
  
  _commandServer.RegisterCommandHandler<protocol::AcCmdCRIncubateEgg>(
    [this](ClientId clientId, auto& command)
    {
      HandleIncubateEgg(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBoostIncubateEgg>(
    [this](ClientId clientId, auto& command)
    {
      HandleBoostIncubateEgg(clientId, command);
    });
  
  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestPetBirth>(
    [this](ClientId clientId, auto& command)
    {
      HandleRequestPetBirth(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRPetBornResult>(
    [this](ClientId clientId, auto& command)
    {
      HandlePetBornResult(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBoostIncubateInfoList>(
    [this](ClientId clientId, auto& command)
    {
      HandleBoostIncubateInfoList(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandRequestNpcDressList>(
    [this](ClientId clientId, const auto& message)
    {
      HandleRequestNpcDressList(clientId, message);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRHousingBuild>(
    [this](ClientId clientId, auto& command)
    {
      HandleHousingBuild(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRHousingRepair>(
    [this](ClientId clientId, auto& command)
    {
      HandleHousingRepair(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdRCMissionEvent>(
    [this](ClientId clientId, auto& command)
    {
      HandleMissionEvent(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRMountGroupForce>(
    [this](ClientId clientId, auto& command)
    {
      HandleMountGroupForce(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandKickRanch>(
    [this](ClientId clientId, auto& command)
    {
      if (town::IsTown(GetClientContext(clientId).visitingRancherUid))
      {
        protocol::RanchCommandKickRanchCancel cancel{};
        _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){return cancel;});
        return;
      }

      protocol::RanchCommandKickRanchOK response{};
      _commandServer.QueueCommand<decltype(response)>(clientId, [response](){return response;});

      protocol::RanchCommandKickRanchNotify notify{
        .characterUid = command.characterUid};

      const auto& clientContext = GetClientContext(clientId);
      for (const ClientId& ranchClientId : _ranches[clientContext.visitingRancherUid].clients)
      {
        _commandServer.QueueCommand<decltype(notify)>(
          ranchClientId,
          [notify]()
          {
            return notify;
          });
      }
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCROpCmd>(
    [this](ClientId clientId, auto& command)
    {
      HandleOpCmd(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::RanchCommandRequestLeagueTeamList>(
    [this](ClientId clientId, auto& command)
    {
      HandleRequestLeagueTeamList(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRMountFamilyTree>(
    [this](ClientId clientId, auto& command)
    {
      if (HandleMountFamilyTree(clientId, command))
        _mountFamilyTreeDeferrer.Defer(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRecoverMount>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRecoverMount(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRWithdrawGuildMember>(
    [this](ClientId clientId, const auto& command)
    {
      HandleWithdrawGuild(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRCheckStorageItem>(
    [this](ClientId clientId, const auto& command)
    {
      HandleCheckStorageItem(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRGuildMemberList>(
    [this](ClientId clientId, const auto& command)
    {
      HandleGetGuildMemberList(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestGuildMatchInfo>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRequestGuildMatchInfo(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUpdateGuildMemberGrade>(
    [this](ClientId clientId, const auto& command)
    {
      HandleUpdateGuildMemberGrade(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeAge>(
    [this](ClientId clientId, const auto& command)
    {
      HandleChangeAge(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRHideAge>(
    [this](ClientId clientId, const auto& command)
    {
      HandleHideAge(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeSkillCardPreset>(
    [this](ClientId clientId, const auto& command)
    {
      HandleChangeSkillCardPreset(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRInviteGuildJoin>(
    [this](ClientId clientId, const auto& command)
    {
      HandleInviteToGuild(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCREmblemList>(
    [this](ClientId clientId, const auto& command)
    {
      HandleGetEmblemList(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRChangeNickname>(
    [this](ClientId clientId, const auto& command)
    {
      HandleChangeNickname(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUpdateDailyQuest>(
    [this](ClientId clientId, const auto& command)
    {
      HandleUpdateDailyQuest(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRegisterDailyQuestGroup>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRegisterDailyQuestGroup(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestDailyQuestReward>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRequestDailyQuestReward(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRegisterQuest>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRegisterQuest(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestQuestReward>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRequestQuestReward(clientId, command);
      });
  
  _commandServer.RegisterCommandHandler<protocol::AcCmdCRGiveupQuest>(
    [this](ClientId clientId, const auto& command)
    {
      HandleGiveupQuest(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRConfirmItem>(
    [this](ClientId clientId, const auto& command)
    {
      HandleConfirmItem(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRConfirmSetItem>(
    [this](ClientId clientId, const auto& command)
    {
      HandleConfirmSetItem(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBuyOwnItem>(
    [this](ClientId clientId, const auto& command)
    {
      HandleBuyOwnItem(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRSendGift>(
    [this](ClientId clientId, const auto& command)
    {
      HandleSendGift(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCROpenRandomBox>(
    [this](ClientId clientId, const auto& command)
    {
      HandleOpenRandomBox(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRPasswordAuth>(
    [this](ClientId clientId, const auto& command)
    {
      HandlePasswordAuth(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRUpdateMountInfo>(
    [this](ClientId clientId, const auto& command)
    {
      HandleUpdateMountInfo(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRInviteUser>(
    [this](ClientId clientId, const auto& command)
    {
      HandleInviteUser(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRRequestUser>(
    [this](ClientId clientId, const auto& command)
    {
      HandleRequestUser(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingTakeMoney>(
    [this](ClientId clientId, const auto& command)
    {
      HandleBreedingTakeMoney(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRExpandMountSlot>(
    [this](ClientId clientId, const auto& command)
    {
      HandleExpandMountSlot(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingWishlistAdd>(
    [this](ClientId clientId, const auto& command)
    {
      HandleBreedingWishlistAdd(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRBreedingWishlistDel>(
    [this](ClientId clientId, const auto& command)
    {
      HandleBreedingWishlistDelete(clientId, command);
    });

  _commandServer.RegisterCommandHandler<protocol::AcCmdCRAchievementUpdateProperty>(
    [this](ClientId clientId, const auto& command)
    {
      HandleUpdateAchievementProperty(clientId, command);
    });
}

void RanchDirector::Initialize()
{
  _breedingMarket.Initialize();

  ScheduleFoalMaturityCheck();

  spdlog::debug(
    "Ranch server listening on {}:{}",
    GetConfig().listen.address.to_string(),
    GetConfig().listen.port);

  _commandServer.BeginHost(GetConfig().listen.address, GetConfig().listen.port);
}

void RanchDirector::Terminate()
{
  _breedingMarket.Terminate();
  _commandServer.EndHost();
}

void RanchDirector::Tick()
{
  _breedingMarket.Tick();
  _scheduler.Tick();
}

void RanchDirector::TickHerd(const data::Uid rancherUid, RanchInstance& ranchInstance)
{
  constexpr std::chrono::seconds TraitsRefreshInterval{2};

  const auto now = RanchHerd::Clock::now();
  if (now >= ranchInstance.herdTraitsRefreshTime
    || ranchInstance.herdTraitsHorseCount != ranchInstance.tracker.GetHorses().size())
  {
    ranchInstance.herdTraitsRefreshTime = now + TraitsRefreshInterval;
    ranchInstance.herdTraitsHorseCount = ranchInstance.tracker.GetHorses().size();
    RefreshHerdTraits(rancherUid, ranchInstance);
  }

  ranchInstance.herd.Tick(
    ranchInstance.tracker.GetHorses(),
    now,
    [this](const ClientId clientId, const RanchHerd::Command& herdCommand)
    {
      std::visit(
        [this, clientId](const auto& command)
        {
          _commandServer.QueueCommand<std::decay_t<decltype(command)>>(
            clientId,
            [command]()
            {
              return command;
            });
        },
        herdCommand);
    });
}

void RanchDirector::RefreshHerdTraits(
  const data::Uid rancherUid,
  RanchInstance& ranchInstance)
{
  const auto& horseRegistry = GetServerInstance().GetHorseRegistry();
  const auto tendencyCounts = CountTendencies(GetOwnedHorses(rancherUid));

  RanchHerd::TraitsMap traits;
  for (const auto horseUid : ranchInstance.tracker.GetHorses() | std::views::keys)
  {
    const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
    if (not horseRecord)
      continue;

    horseRecord->Immutable([&horseRegistry, &traits, &tendencyCounts](const data::Horse& horse)
    {
      // The group force does not work while the ranch lacks the horses for it.
      const auto* groupForce = horseRegistry.GetGroupForce(horse.spirit());
      if (groupForce && not IsGroupForceAvailable(*groupForce, tendencyCounts))
        groupForce = nullptr;

      traits.emplace(horse.uid(), BuildRanchHorseTraits(horse, groupForce));
    });
  }

  ranchInstance.herd.SetHorseTraits(std::move(traits));
}

std::vector<data::Uid> RanchDirector::GetOwnedHorses(const data::Uid characterUid)
{
  std::vector<data::Uid> horseUids;

  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(characterUid);
  if (not characterRecord)
    return horseUids;

  characterRecord.Immutable([&horseUids](const data::Character& character)
  {
    horseUids = character.horses();
    if (character.mountUid() != data::InvalidUid
      && std::ranges::find(horseUids, character.mountUid()) == horseUids.cend())
    {
      horseUids.emplace_back(character.mountUid());
    }
  });

  return horseUids;
}

TendencyCounts RanchDirector::CountTendencies(
  const std::vector<data::Uid>& horseUids)
{
  TendencyCounts tendencyCounts;
  for (const auto horseUid : horseUids)
  {
    const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
    if (not horseRecord)
      continue;

    horseRecord->Immutable([&tendencyCounts](const data::Horse& horse)
    {
      ++tendencyCounts[horse.tendency()];
    });
  }

  return tendencyCounts;
}

void RanchDirector::RefreshMaturingFoals(
  const data::Uid characterUid,
  ClientContext& clientContext)
{
  clientContext.maturingFoals = GetServerInstance().GetHorseSystem().PromoteMaturedFoals(characterUid);
}

void RanchDirector::ScheduleFoalMaturityCheck() noexcept
{
  _scheduler.Queue(
    [this]()
    {
      RunFoalMaturityCheck();
      ScheduleFoalMaturityCheck();
    },
    Scheduler::Clock::now() + FoalMaturityCheckInterval);
}

void RanchDirector::RunFoalMaturityCheck()
{
  const auto now = data::Clock::now();

  for (auto& [clientId, clientContext] : _clients)
  {
    if (not clientContext.isAuthenticated
      || clientContext.maturingFoals.empty())
    {
      continue;
    }

    for (auto foalIter = clientContext.maturingFoals.begin();
      foalIter != clientContext.maturingFoals.end();)
    {
      if (now < foalIter->second)
      {
        ++foalIter;
        continue;
      }

      const auto horseUid = foalIter->first;
      const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);

      bool isFoal = false;
      if (horseRecord)
      {
        horseRecord->Immutable([&isFoal](const data::Horse& horse)
        {
          isFoal = horse.type() == data::Horse::Type::Foal;
        });
      }

      if (isFoal)
      {
        horseRecord->Mutable([](data::Horse& horse)
        {
          horse.type() = data::Horse::Type::Adult;
        });

        AnnounceFoalGrewUp(
          clientId,
          clientContext.characterUid,
          horseUid);
      }

      foalIter = clientContext.maturingFoals.erase(foalIter);
    }
  }
}

void RanchDirector::AnnounceFoalGrewUp(
  const ClientId clientId,
  const data::Uid characterUid,
  const data::Uid horseUid)
{
  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
  if (not horseRecord)
    return;

  protocol::AcCmdRCUpdateMountInfoNotify growUp{
      .characterUid = characterUid,
      .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::PutHorseInRentOrBreedingSystem};
  horseRecord->Immutable([&growUp](const data::Horse& horse)
  {
    protocol::BuildProtocolHorse(growUp.horse, horse);
  });

  _commandServer.QueueCommand<decltype(growUp)>(
    clientId,
    [growUp]()
    {
      return growUp;
    });

  protocol::AcCmdRCAddIdleMountInfoNotify addNotify{};
  addNotify.horse.horseOid = _ranches[characterUid].tracker.GetHorseOid(horseUid);
  _ranches[characterUid].herd.RespawnHorse(horseUid);
  horseRecord->Immutable([&addNotify](const data::Horse& horse)
  {
    protocol::BuildProtocolHorse(addNotify.horse.horse, horse);
  });

  const auto& clientContext = GetClientContext(clientId);
  if (clientContext.visitingRancherUid == characterUid)
  {
    // The owner is on their own ranch; broadcast the new idle mount to everyone there.
    for (const ClientId& ranchClientId : _ranches[characterUid].clients)
    {
      _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
        ranchClientId,
        [addNotify]()
        {
          return addNotify;
        });
    }
  }
  else
  {
    _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
      clientId,
      [addNotify]()
      {
        return addNotify;
      });

    protocol::AcCmdRCMobDead mobDead{
      .mobOid = addNotify.horse.horseOid};
    _commandServer.QueueCommand<protocol::AcCmdRCMobDead>(
      clientId,
      [mobDead]()
      {
        return mobDead;
      });
  }
}

void RanchDirector::ReturnHorseToNature(
  data::Uid characterUid,
  data::Uid horseUid,
  std::string userName,
  const bool breedingAbandon)
{
  bool isHorseValid = false;
  GetServerInstance().GetDataDirector().GetCharacter(characterUid).Mutable(
    [&isHorseValid, horseUid](data::Character& character)
    {
      const auto horseIter = std::ranges::find(character.horses(), horseUid);
      isHorseValid = horseIter != character.horses().end();
      if (not isHorseValid)
        return;
      
        // Remove horse from character
      character.horses().erase(horseIter);
    });

  if (not isHorseValid)
    // TODO: log?
    return;

  // Remove horse from ranch tracker
  auto& ranchInstance = _ranches[characterUid];
  const auto horseOid = ranchInstance.tracker.GetHorseOid(horseUid);
  ranchInstance.tracker.RemoveHorse(horseUid);

  // The horse leaves through the portal, except for a foal which was abandoned right after breeding.
  const bool isLeaving = not breedingAbandon && ranchInstance.herd.ReleaseHorse(horseUid);
  if (not isLeaving && horseOid != tracker::InvalidEntityOid)
  {
    const protocol::AcCmdRCMobDead mobDead{.mobOid = horseOid};
    for (const ClientId& ranchClientId : ranchInstance.clients)
    {
      _commandServer.QueueCommand<protocol::AcCmdRCMobDead>(
        ranchClientId,
        [mobDead]()
        {
          return mobDead;
        });
    }
  }

  // Keep horse record in cache for the family tree

  spdlog::info("User {} returned horse {} to nature",
    userName,
    horseUid);
}

std::vector<data::Uid> RanchDirector::GetOnlineCharacters()
{
  std::vector<data::Uid> onlineCharacterUids;

  for (const auto& clientContext : _clients | std::views::values)
  {
    if (not clientContext.isAuthenticated)
      continue;
    onlineCharacterUids.emplace_back(clientContext.characterUid);
  }

  return onlineCharacterUids;
}

std::optional<data::Uid> RanchDirector::FindTownChannel(
  const std::optional<uint32_t> channel) const
{
  const auto hasSpace = [this](const data::Uid townUid)
  {
    const auto ranchIter = _ranches.find(townUid);
    return ranchIter == _ranches.cend()
      || ranchIter->second.clients.size() < MaxRanchCharacterCount;
  };

  if (channel)
  {
    if (*channel < 1 || *channel > town::ChannelCount)
      return std::nullopt;

    const auto townUid = town::GetChannelUid(*channel);
    return hasSpace(townUid) ? std::optional{townUid} : std::nullopt;
  }

  for (uint32_t candidate = 1; candidate <= town::ChannelCount; ++candidate)
  {
    const auto townUid = town::GetChannelUid(candidate);
    if (hasSpace(townUid))
      return townUid;
  }

  return std::nullopt;
}

data::Uid RanchDirector::GetVisitedRancherUid(const data::Uid characterUid) const
{
  for (const auto& clientContext : _clients | std::views::values)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated)
      return clientContext.visitingRancherUid;
  }

  return data::InvalidUid;
}

void RanchDirector::HandleNetworkTick()
{
  try
  {
    _mountFamilyTreeDeferrer.Tick();
    _enterRanchDeferrer.Tick();
    _tryBreedingDeferrer.Tick();

    for (auto& [rancherUid, ranchInstance] : _ranches)
    {
      if (not ranchInstance.clients.empty())
        TickHerd(rancherUid, ranchInstance);
    }
  }
  catch (const std::exception& x)
  {
    spdlog::error("Exception in a network tick of ranch director: {}", x.what());
  }
}

void RanchDirector::HandleClientConnected(ClientId clientId)
{
  spdlog::debug(
    "Client {} connected to the ranch server from {}",
    clientId,
    _commandServer.GetClientAddress(clientId).to_string());
  _clients.try_emplace(clientId);
}

void RanchDirector::HandleClientDisconnected(ClientId clientId)
{
  spdlog::info("Client {} disconnected from the ranch server", clientId);

  const auto& clientContext = GetClientContext(clientId, false);
  if (clientContext.isAuthenticated)
  {
    HandleRanchLeave(clientId);
  }

  _clients.erase(clientId);
}

void RanchDirector::Disconnect(data::Uid characterUid)
{
  for (auto& clientContext : _clients)
  {
    if (clientContext.second.characterUid == characterUid
      && clientContext.second.isAuthenticated)
    {
      _commandServer.DisconnectClient(clientContext.first);
      return;
    }
  }
}

bool RanchDirector::LeaveRanch(data::Uid characterUid)
{
  std::optional<ClientId> ranchClientId;

  for (const auto& [clientId, clientContext] : _clients)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated
      && clientContext.visitingRancherUid != data::InvalidUid)
    {
      ranchClientId = clientId;
      break;
    }
  }

  if (not ranchClientId)
    return false;

  RemoveClientFromRanch(*ranchClientId, _clients.at(*ranchClientId));

  const protocol::AcCmdCRLeaveRanchOK response{};
  _commandServer.QueueCommand<protocol::AcCmdCRLeaveRanchOK>(
    *ranchClientId,
    [response]()
    {
      return response;
    });
  return true;
}

void RanchDirector::BroadcastSetIntroductionNotify(
  uint32_t characterUid,
  const std::string& introduction)
{
  const auto& clientContext = GetClientContextByCharacterUid(characterUid);

  protocol::RanchCommandSetIntroductionNotify notify{
    .characterUid = characterUid,
    .introduction = introduction};

  for (const ClientId& ranchClientId : _ranches[clientContext.visitingRancherUid].clients)
  {
    // Prevent broadcast to self.
    if (ranchClientId == clientContext.characterUid)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::BroadcastUpdateMountInfoNotify(
  const data::Uid characterUid,
  const data::Uid rancherUid,
  const data::Uid horseUid)
{
  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
    horseUid);

  protocol::AcCmdRCUpdateMountInfoNotify notify{};
  horseRecord->Immutable([&notify](const data::Horse& horse)
  {
    protocol::BuildProtocolHorse(notify.horse, horse);
  });

  for (const ClientId& ranchClientId : _ranches[rancherUid].clients)
  {
    const auto& ranchClientContext = GetClientContext(ranchClientId);

    // Prevent broadcast to self.
    if (ranchClientContext.characterUid == characterUid)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::SummonCharacter(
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
  catch (const std::exception&)
  {
    // Dont care if the client is not found, we just won't send the notification
  }
}

bool RanchDirector::SendObserverState(
  const data::Uid characterUid,
  const bool isObserver)
{
  try
  {
    const auto clientId = GetClientIdByCharacterUid(characterUid);

    const protocol::RanchCommandOpCmdOK response{
      .observerState = isObserver
        ? protocol::RanchCommandOpCmdOK::Observer::Enabled
        : protocol::RanchCommandOpCmdOK::Observer::Disabled};

    _commandServer.QueueCommand<protocol::RanchCommandOpCmdOK>(
      clientId,
      [response]()
      {
        return response;
      });
    return true;
  }
  catch (const std::exception&)
  {
    // The character is not on any ranch.
    return false;
  }
}

void RanchDirector::SendStorageNotification(
  data::Uid characterUid,
  protocol::AcCmdCRRequestStorage::Category category)
{
  try
  {
    const auto& clientId = GetClientIdByCharacterUid(characterUid);

    // Setting pageCountAndNotification to 0b1 and category is enough
    protocol::AcCmdCRRequestStorageOK response{
      .category = category,
      .pageCountAndNotification = 0b1};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
  }
  catch (const std::exception&)
  {
  }
}

void RanchDirector::BroadcastChangeAgeNotify(
  const data::Uid characterUid,
  const data::Uid rancherUid,
  protocol::AcCmdCRChangeAge::Age age
)
{
  protocol::AcCmdRCChangeAgeNotify notify{
    .characterUid = characterUid,
    .age = age
  };

  for (const ClientId& ranchClientId : _ranches[rancherUid].clients)
  {
    const auto& ranchClientContext = GetClientContext(ranchClientId);

    // Prevent broadcast to self.
    if (ranchClientContext.characterUid == characterUid)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::BroadcastHideAgeNotify(
  const data::Uid characterUid,
  const data::Uid rancherUid,
  protocol::AcCmdCRHideAge::Option option
)
{
  protocol::AcCmdRCHideAgeNotify notify{
    .characterUid = characterUid,
    .option = option
  };

  for (const ClientId& ranchClientId : _ranches[rancherUid].clients)
  {
    const auto& ranchClientContext = GetClientContext(ranchClientId);

    // Prevent broadcast to self.
    if (ranchClientContext.characterUid == characterUid)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::BroadcastUpdateGuildMemberGradeNotify(
  data::Uid guildUid,
  data::Uid characterUid,
  protocol::GuildRole guildRole)
{
  // TODO: Identify fields
  protocol::AcCmdRCUpdateGuildMemberGradeNotify notify{
    .guildUid = guildUid,
    .unk1 = data::InvalidUid,
    .targetCharacterUid = characterUid,
    .unk3 = protocol::GuildRole::Member,
    .guildRole = guildRole
  };

  // Notify all (online) guild members
  GetServerInstance().GetDataDirector().GetGuild(guildUid).Immutable([this, &notify](const data::Guild& guild)
  {
    for (const auto& guildMember : guild.members())
    {
      // Self broadcast is needed, OK response is not sufficient
      for (auto& [clientId, clientContext] : _clients)
      {
        // Skip offline clients
        if (not clientContext.isAuthenticated)
          continue;

        // Client is not a guild member
        if (clientContext.characterUid != guildMember)
          continue;
        
        _commandServer.QueueCommand<decltype(notify)>(
          clientId,
          [notify]()
          {
            return notify;
          });
      }
    }
  });
}

void RanchDirector::SendGuildInviteDeclined(
  data::Uid characterUid,
  data::Uid inviterCharacterUid,
  std::string inviterCharacterName,
  data::Uid guildUid)
{
  // Send AcCmdCRInviteGuildJoinCancel?
  const protocol::AcCmdCRInviteGuildJoinCancel reply{
    .unk0 = characterUid,
    .unk1 = inviterCharacterUid,
    .unk2 = inviterCharacterName,
    .error = protocol::GuildError::InviteRejected,
    .unk4 = guildUid // is this true?
  };

  try
  {
    _commandServer.QueueCommand<decltype(reply)>(
      GetClientIdByCharacterUid(inviterCharacterUid),
      [reply]()
      {
        return reply;
      });
  }
  catch (const std::exception&)
  {
    // Inviter is no longer offline
    return;
  }
}

void RanchDirector::SendGuildInviteAccepted(
  const data::Uid guildUid,
  const data::Uid characterUid,
  const std::string& newMemberCharacterName)
{
  protocol::AcCmdRCAcceptGuildJoinNotify notify{
    .guildMemberCharacterUid = 0,
    .newMemberCharacterUid = characterUid,
    .newMemberCharacterName = newMemberCharacterName};
  
  // Notify (online) guild members that a new member is in
  for (const auto& client : _clients)
  {
    const auto& clientContext = client.second;
    // Notify online characters only
    if (not clientContext.isAuthenticated)
    {
      continue;
    }
    
    const auto& clientId = client.first;
    bool isCharacterInGuild = false;
    GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
      [guildUid, &isCharacterInGuild, &notify](const data::Character& character)
    {
      if (character.guildUid() == guildUid)
      {
        notify.guildMemberCharacterUid = character.uid();
        isCharacterInGuild = true;
      }
    });

    if (not isCharacterInGuild)
    {
      continue;
    }

    _commandServer.QueueCommand<decltype(notify)>(
      clientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::AddRanchHorse(
  const data::Uid rancherUid,
  const data::Uid horseUid)
{
  auto& ranchInstance = _ranches[rancherUid];
  ranchInstance.tracker.AddHorse(horseUid);
}

ServerInstance& RanchDirector::GetServerInstance()
{
  return _serverInstance;
}

Config::Ranch& RanchDirector::GetConfig()
{
  return GetServerInstance().GetSettings().ranch;
}

RanchDirector::ClientContext& RanchDirector::GetClientContext(
  const ClientId clientId,
  const bool requireAuthentication)
{
  const auto clientIter = _clients.find(clientId);
  if (clientIter == _clients.cend())
    throw std::runtime_error("Ranch client is not available");

  auto& clientContext = clientIter->second;
  if (requireAuthentication && not clientContext.isAuthenticated)
    throw std::runtime_error("Ranch client is not authenticated");

  return clientContext;
}

ClientId RanchDirector::GetClientIdByCharacterUid(data::Uid characterUid)
{
  for (auto& [clientId, clientContext] : _clients)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated)
      return clientId;
  }

  throw std::runtime_error("Character not associated with any client");
}

RanchDirector::ClientContext& RanchDirector::GetClientContextByCharacterUid(
  data::Uid characterUid)
{
  for (auto& clientContext : _clients | std::views::values)
  {
    if (clientContext.characterUid == characterUid
      && clientContext.isAuthenticated)
      return clientContext;
  }

  throw std::runtime_error("Character not associated with any client");
}

bool RanchDirector::HandleEnterRanch(
  ClientId clientId,
  const protocol::AcCmdCREnterRanch& command)
{
  auto& clientContext = GetClientContext(clientId, false);

  const bool isTown = town::IsTown(command.rancherUid);

  std::optional<Record<data::Character>> rancherRecord;
  if (not isTown)
  {
    rancherRecord = GetServerInstance().GetDataDirector().GetCharacterCache().Get(
      command.rancherUid);
  }

  if (not isTown && not rancherRecord)
    throw std::runtime_error(
      std::format("Rancher's character '{}' not available", command.rancherUid));

  if (not clientContext.isAuthenticated)
  {
    clientContext.isAuthenticated = GetServerInstance().GetOtpSystem().AuthorizeCode(
      command.characterUid, command.otp);
  }

  // Determine whether the ranch is locked.
  bool isRanchLocked = false;
  if (not isTown && command.rancherUid != command.characterUid)
  {
    rancherRecord->Immutable(
      [&isRanchLocked](const data::Character& character)
      {
        isRanchLocked = character.isRanchLocked();
      });
  }

  auto& ranchInstance = _ranches[command.rancherUid];

  const bool isRanchFull = ranchInstance.clients.size() >= MaxRanchCharacterCount;

  if (not clientContext.isAuthenticated
    || isRanchLocked
    || isRanchFull)
  {
    protocol::RanchCommandEnterRanchCancel response{};
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });

    return false;
  }

  clientContext.characterUid = command.characterUid;
  clientContext.visitingRancherUid = command.rancherUid;

  clientContext.userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;

  if (command.characterUid == command.rancherUid)
  {
    RefreshMaturingFoals(command.characterUid, clientContext);
    GetServerInstance().GetHorseSystem().RepairLineages(command.characterUid);
    GetServerInstance().GetHorseSystem().ApplyDailyCareTick(command.characterUid);
  }

  protocol::AcCmdCREnterRanchOK response{
    .rancherUid = command.rancherUid,
    .league = {
      .type = protocol::League::Type::Platinum,
      .rankingPercentile = 50}};

  if (isTown)
  {
    response.rancherName = town::GetName(command.rancherUid);
    response.ranchName = response.rancherName;
  }
  else
  {
    rancherRecord->Immutable(
      [this, &response, &ranchInstance](
        const data::Character& rancher) mutable
      {
        const auto& rancherName = rancher.name();
        const bool endsWithPlural = rancherName.ends_with("s") || rancherName.ends_with("S");
        const std::string possessiveSuffix = endsWithPlural ? "'" : "'s";

        response.rancherName = rancherName;
        response.ranchName = std::format("{}{} ranch", rancherName, possessiveSuffix);
        response.horseSlots = static_cast<uint8_t>(rancher.horseSlotCount());
        response.ranchProgress = rancher.ranchManagement.ranchExperience();

        for (const auto& horseUid : rancher.horses())
        {
          ranchInstance.tracker.AddHorse(horseUid);
        }

        // Fill the housing info.
        const auto housingRecords = GetServerInstance().GetDataDirector().GetHousingCache().Get(
          rancher.housing());
        if (housingRecords)
        {
          const auto& housingRegistry = GetServerInstance().GetHousingRegistry();

          auto activeIncubatorUid = data::InvalidUid;
          uint32_t activeIncubatorPriority = 0;

          for (const auto& housingRecord : *housingRecords)
          {
            housingRecord.Immutable(
              [&housingRegistry, &activeIncubatorUid, &activeIncubatorPriority](
                const data::Housing& housing)
              {
                const auto* housingInfo = housingRegistry.GetHousing(housing.housingId());
                if (not housingInfo || housingInfo->category != registry::IncubatorCategory)
                  return;

                const uint32_t priority = housingInfo->value2 > 0 && housing.durability() > 0
                  ? 2u
                  : 1u;

                if (priority > activeIncubatorPriority)
                {
                  activeIncubatorPriority = priority;
                  activeIncubatorUid = housing.uid();
                }
              });
          }

          for (const auto& housingRecord : *housingRecords)
          {
            housingRecord.Immutable([&response, &housingRegistry, activeIncubatorUid](
              const data::Housing& housing){

              const auto* housingInfo = housingRegistry.GetHousing(housing.housingId());

              const bool isIncubator = housingInfo
                && housingInfo->category == registry::IncubatorCategory;

              if (isIncubator)
              {
                if (housing.uid() != activeIncubatorUid)
                  return;

                response.incubatorUseCount = std::max<uint32_t>(housing.durability(), 1);
                response.incubatorSlots = static_cast<uint8_t>(housingInfo->value);
              }

              protocol::BuildProtocolHousing(response.housing.emplace_back(), housing, isIncubator);
            });
          }
        }
        else
        {
          spdlog::warn("Housing records not available for rancher {} ({})", rancherName, rancher.uid());
        }

        if (rancher.isRanchLocked())
          response.bitset = protocol::AcCmdCREnterRanchOK::Bitset::IsLocked;

        // Fill the incubator info.
        const auto eggRecords = GetServerInstance().GetDataDirector().GetEggCache().Get(
          rancher.eggs());
        if (eggRecords)
        {
          for (auto& eggRecord : *eggRecords)
          {
            eggRecord.Immutable(
              [this, &response](const data::Egg& egg)
              {
                // retrieve hatchDuration
                const registry::EggInfo eggTemplate = _serverInstance.GetPetRegistry().GetEggInfo(
                  egg.itemTid());
                const auto hatchingDuration = eggTemplate.hatchDuration;
                protocol::BuildProtocolEgg(response.incubator[egg.incubatorSlot()], egg, hatchingDuration );
              });
          }
        }
      });
  }

  // Add the character to the ranch.
  ranchInstance.tracker.AddCharacter(
    command.characterUid);

  // The character that is currently entering the ranch.
  protocol::RanchCharacter characterEnteringRanch;

  // Disabled in favour of manual mob control `AcCmdRCMobAddMob`
  constexpr bool PopulateRanchHorses = false;
  if (PopulateRanchHorses)
  {
    // Add the ranch horses.
    for (auto [horseUid, horseOid] : ranchInstance.tracker.GetHorses())
    {
      auto& ranchHorse = response.horses.emplace_back();
      ranchHorse.horseOid = horseOid;

      auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
      if (not horseRecord)
        throw std::runtime_error(
          std::format("Ranch horse [{}] not available", horseUid));

      horseRecord->Immutable([&ranchHorse](const data::Horse& horse)
      {
        protocol::BuildProtocolHorse(ranchHorse.horse, horse);
      });
    }
  }

  // Add the ranch characters.
  for (const auto& [characterUid, trackedCharacter] : ranchInstance.tracker.GetCharacters())
  {
    auto& protocolCharacter = response.characters.emplace_back();
    protocolCharacter.oid = trackedCharacter.oid;
    protocolCharacter.busyState = trackedCharacter.busyState;

    auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(characterUid);
    if (not characterRecord)
      throw std::runtime_error(
        std::format("Ranch character [{}] not available", characterUid));

    characterRecord.Immutable([this, &protocolCharacter](const data::Character& character)
    {
      protocolCharacter.uid = character.uid();
      protocolCharacter.name = character.name();
      protocolCharacter.role = character.role() == data::Character::Role::GameMaster
        ? protocol::RanchCharacter::Role::GameMaster
        : character.role() == data::Character::Role::Op
          ? protocol::RanchCharacter::Role::Op
          : protocol::RanchCharacter::Role::User;
      protocolCharacter.introduction = character.introduction();

      protocol::BuildProtocolCharacter(protocolCharacter.character, character);

      // Character's equipment.
      const auto equipment = GetServerInstance().GetDataDirector().GetItemCache().Get(
        character.characterEquipment());
      if (not equipment)
      {
        throw std::runtime_error(
          std::format(
            "Ranch character's [{} ({})] equipment is not available",
            character.name(),
            character.uid()));
      }

      protocol::BuildProtocolItems(protocolCharacter.characterEquipment, *equipment);

      // Character's settings.
      const auto settingsRecord = GetServerInstance().GetDataDirector().GetSettings(
        character.settingsUid());

      if (settingsRecord)
      {
        settingsRecord.Immutable(
          [&protocolCharacter, &character](const data::Settings& settings)
        {
          if (settings.hideAge())
            return;

          protocolCharacter.age = static_cast<uint8_t>(settings.age());
          // todo: use model constant
          protocolCharacter.gender = character.parts.modelId() == 10
              ? protocol::RanchCharacter::Gender::Boy
              : protocol::RanchCharacter::Gender::Girl;
        });
      }

      // Character's mount.
      const auto mountRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
        character.mountUid());
      if (not mountRecord)
      {
        throw std::runtime_error(
          std::format(
            "Ranch character's [{} ({})] mount [{}] is not available",
            character.name(),
            character.uid(),
            character.mountUid()));
      }

      mountRecord->Immutable([&protocolCharacter](const data::Horse& horse)
      {
        protocol::BuildProtocolHorse(protocolCharacter.mount, horse);
        protocolCharacter.rent = {
          .mountUid = horse.uid(),
          .val1 = 0x12};
      });

      // Character's guild
      if (character.guildUid() != data::InvalidUid)
      {
        const auto guildRecord =  GetServerInstance().GetDataDirector().GetGuild(
          character.guildUid());
        if (not guildRecord)
        {
          throw std::runtime_error(
            std::format(
              "Ranch character's [{} ({})] guild [{}] is not available",
              character.name(),
              character.uid(),
              character.guildUid()));
        }

        guildRecord.Immutable([&protocolCharacter](const data::Guild& guild)
        {
          protocol::BuildProtocolGuild(protocolCharacter.guild, guild);
        });
      }

      // Character's pet
      if (character.petUid() != data::InvalidUid)
      {
        const auto petRecord =  GetServerInstance().GetDataDirector().GetPet(
          character.petUid());
        if (not petRecord)
        {
          throw std::runtime_error(
            std::format(
              "Ranch character's [{} ({})] pet [{}] is not available",
              character.name(),
              character.uid(),
              character.petUid()));
        }

        petRecord.Immutable([&protocolCharacter](const data::Pet& pet)
        {
          protocol::BuildProtocolPet(protocolCharacter.pet, pet);
        });
      }
    });

    if (command.characterUid == characterUid)
    {
      characterEnteringRanch = protocolCharacter;
    }
  }

  // Build the idle-mount notifies for every ranch horse
  std::vector<protocol::AcCmdRCAddIdleMountInfoNotify> idleMountNotifies;
  for (auto [horseUid, horseOid] : ranchInstance.tracker.GetHorses())
  {
    const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
    if (not horseRecord)
      return true;

    protocol::AcCmdRCAddIdleMountInfoNotify notify{};
    notify.horse.horseOid = horseOid;
    horseRecord->Immutable([&notify](const data::Horse& horse)
    {
      protocol::BuildProtocolHorse(notify.horse.horse, horse);
    });

    idleMountNotifies.emplace_back(std::move(notify));
  }

  // Todo: Roll the code for the connecting client.
  _commandServer.SetCode(clientId, {});
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  // Send all the ranch horses with AddIdleMountInfoNotify to the entering player.
  for (const auto& notify : idleMountNotifies)
  {
    _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
      clientId,
      [notify]()
      {
        return notify;
      });
  }

  // Notify to all other players of the entering player.
  protocol::RanchCommandEnterRanchNotify ranchJoinNotification{
    .character = characterEnteringRanch};

  // Iterate over all the clients connected
  // to the ranch and broadcast join notification.
  for (ClientId ranchClient : ranchInstance.clients)
  {
    _commandServer.QueueCommand<decltype(ranchJoinNotification)>(
      ranchClient,
      [ranchJoinNotification](){
        return ranchJoinNotification;
      });
  }

  ranchInstance.clients.emplace(clientId);
  ranchInstance.herd.AddClient(clientId);
  // Tell the client right away where its horses are, before it creates them.
  TickHerd(command.rancherUid, ranchInstance);

  return false;
}

void RanchDirector::HandleRanchLeave(ClientId clientId)
{
  auto& clientContext = GetClientContext(clientId);

  RemoveClientFromRanch(clientId, clientContext);

  protocol::AcCmdCRLeaveRanchOK response{};
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::RemoveClientFromRanch(
  ClientId clientId,
  ClientContext& clientContext)
{
  const auto ranchIter = _ranches.find(clientContext.visitingRancherUid);
  if (ranchIter == _ranches.cend())
  {
    spdlog::warn(
      "Client {} tried to leave a ranch of {} which is not instanced",
      clientId,
      clientContext.visitingRancherUid);
    return;
  }

  auto& ranchInstance = ranchIter->second;

  ranchInstance.tracker.RemoveCharacter(clientContext.characterUid);
  ranchInstance.clients.erase(clientId);
  ranchInstance.herd.RemoveClient(clientId);

  protocol::AcCmdCRLeaveRanchNotify notify{
    .characterId = clientContext.characterUid};

  for (const ClientId& ranchClientId : ranchInstance.clients)
  {
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }

  clientContext.visitingRancherUid = data::InvalidUid;
}

void RanchDirector::HandleChat(
  ClientId clientId,
  const protocol::AcCmdCRRanchChat& chat)
{
  const auto& clientContext = GetClientContext(clientId);

  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];

  std::string characterName;
  characterRecord.Immutable([&characterName](const data::Character& character)
  {
    characterName = character.name();
  });

  std::string ranchersName;
  if (town::IsTown(clientContext.visitingRancherUid))
  {
    ranchersName = town::GetName(clientContext.visitingRancherUid);
  }
  else
  {
    const auto rancherRecord = GetServerInstance().GetDataDirector().GetCharacter(
      clientContext.visitingRancherUid);
    rancherRecord.Immutable([&ranchersName](const data::Character& rancher)
    {
      ranchersName = std::format("{}'s ranch", rancher.name());
    });
  }

  const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;

  const auto sendAllMessages = [this](
    const ClientId clientId,
    const std::string& sender,
    const bool isSystem,
    const std::vector<std::string>& messages)
  {
    protocol::AcCmdCRRanchChatNotify notify{
      .author = not isSystem ? sender : "",
      .isSystem = isSystem};

    for (const auto& resultMessage : messages)
    {
      notify.message = resultMessage;
      _commandServer.QueueCommand<decltype(notify)>(
        clientId,
        [notify](){ return notify; });
    }
  };

  // Perform moderation and check for any mute ban
  const auto verdict = _serverInstance.GetChatSystem().ProcessChatMessage(
    clientContext.characterUid,
    chat.message);

  // Process commands, even if user has a mute ban
  if (verdict.commandVerdict)
  {
    sendAllMessages(clientId, characterName, true, verdict.commandVerdict->result);
    return;
  }

  // Message is not a command, check if user has been muted
  if (verdict.isMuted)
  {
    if (verdict.isPrevented)
    {
      spdlog::info("[{}] (prevented) {} ({}): {}",
        ranchersName,
        characterName,
        userName,
        chat.message);
    }
    else
    {
      spdlog::info("[{}] (muted) {} ({}): {}",
        ranchersName,
        characterName,
        userName,
        chat.message);
    }
    protocol::AcCmdCRRanchChatNotify notify{
      .author   = verdict.isPrevented ? "AutoMod" : "System",
      .message  = verdict.message,
      .isSystem = true};
    _commandServer.QueueCommand<decltype(notify)>(clientId, [notify](){ return notify; });
    return;
  }

  spdlog::info("[{}] {} ({}): {}",
    ranchersName,
    characterName,
    userName,
    chat.message);

  for (const auto& ranchClientId : ranchInstance.clients)
  {
    sendAllMessages(ranchClientId, characterName, false, {verdict.message});
  }
}

void RanchDirector::HandleSnapshot(
  ClientId clientId,
  const protocol::AcCmdCRRanchSnapshot& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto& ranchInstance = _ranches[clientContext.visitingRancherUid];

  protocol::RanchCommandRanchSnapshotNotify notify{
    .ranchIndex = ranchInstance.tracker.GetCharacter(
      clientContext.characterUid).oid,
    .type = command.type,
  };

  switch (command.type)
  {
    case protocol::AcCmdCRRanchSnapshot::Full:
    {
      if (command.full.ranchIndex != notify.ranchIndex)
        throw std::runtime_error("Client sent a snapshot for an entity it's not controlling");
      notify.full = command.full;
      break;
    }
    case protocol::AcCmdCRRanchSnapshot::Partial:
    {
      if (command.full.ranchIndex != notify.ranchIndex)
        throw std::runtime_error("Client sent a snapshot for an entity it's not controlling");
      notify.partial = command.partial;
      break;
    }
  }

  const bool isFull = command.type == protocol::AcCmdCRRanchSnapshot::Full;
  const auto position = std::bit_cast<std::array<float, 3>>(
    isFull ? command.full.member4 : command.partial.member4);
  ranchInstance.herd.UpdatePlayer(
    clientId,
    {
      .oid = notify.ranchIndex,
      .isOwner = clientContext.characterUid == clientContext.visitingRancherUid,
      .position = {.x = position[0], .z = position[2]},
      .state = isFull ? command.full.action : command.partial.action},
    RanchHerd::Clock::now());
  TickHerd(clientContext.visitingRancherUid, ranchInstance);

  for (const auto& ranchClient : ranchInstance.clients)
  {
    // Do not broadcast to the client that sent the snapshot.
    if (ranchClient == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClient,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::HandleEnterBreedingMarket(
  const ClientId clientId,
  const protocol::AcCmdCREnterBreedingMarket&)
{
  const auto& clientContext = GetClientContext(clientId);

  // The breeding market is where a short lineage is visible, so correct the listed
  // horses before building the response.
  GetServerInstance().GetHorseSystem().RepairLineages(clientContext.characterUid);

  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::RanchCommandEnterBreedingMarketOK response;

  characterRecord.Immutable(
    [this, &response](const data::Character& character)
    {
      // Include all horses in the response
      auto horses = character.horses();
      horses.emplace_back(character.mountUid());

      const auto horseRecords = GetServerInstance().GetDataDirector().GetHorseCache().Get(
        horses);

      for (const auto& horseRecord : *horseRecords)
      {
        auto& protocolHorse = response.stallions.emplace_back();

        // Get the horse data (EnterBreedingMarket has simpler struct)
        bool isRegistered = false;
        horseRecord.Immutable([this, &protocolHorse, &isRegistered](const data::Horse& horse)
        {
          protocolHorse.uid = horse.uid();
          protocolHorse.tid = horse.tid();
          protocolHorse.breedingCombo = static_cast<uint8_t>(
            horse.breedingCombo());
          protocolHorse.lineage = static_cast<uint8_t>(
            horse.lineage());

          // Keep track of whether this horse is a registered stallion
          isRegistered = _breedingMarket.IsRegistered(horse.uid());
        });

        if (not isRegistered)
          continue;

        // Get stallion data and populate the expiresAt field
        const auto& stallionData = _breedingMarket.GetStallionData(protocolHorse.uid);
        if (not stallionData.has_value())
          // Some fatal error occurred, this horse is a stallion but no stallion data
          throw std::runtime_error("Horse is a registered stallion but no stallion data");

        const uint32_t stallionUid = stallionData.value().stallionUid;
        GetServerInstance().GetDataDirector().GetStallion(stallionUid).Immutable(
          [&protocolHorse](const data::Stallion& stallion)
          {
            protocolHorse.expiresAt = util::TimePointToAliciaTime(stallion.expiresAt());
          });
      }
    });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleSearchStallion(
  const ClientId clientId,
  const protocol::AcCmdCRSearchStallion& command)
{
  const auto& clientContext = GetClientContext(clientId);
  clientContext;

  BreedingMarket::SnapshotFilter snapshotFilter{
    .grade = command.grade};

  for (const auto coatUid : command.filterCoats)
  {
    // todo: verify coat
    snapshotFilter.coats.insert(coatUid);
  }

  for (const auto maneUid : command.filterManes)
  {
    // todo: verify mane
    snapshotFilter.manes.insert(maneUid);
  }

  for (const auto tailUid : command.filterTails)
  {
    // todo: verify mane
    snapshotFilter.tails.insert(tailUid);
  }

  snapshotFilter.firstPreferredStat = ConvertProtocolStallionStatToSnapshotStat(
    command.firstRequiredStat);
  snapshotFilter.secondPreferred = ConvertProtocolStallionStatToSnapshotStat(
    command.secondRequiredStat);

  const auto snapshotOrder = ConvertProtocolStallionOrderToSnapshotOrder(
    command.order);

  // todo: cache this
  const auto result = _breedingMarket.CollectMarketSnapshot(
    snapshotOrder,
    snapshotFilter);

  constexpr size_t StallionsPerPage = 8;
  const auto pages = std::views::chunk(result.registrations, StallionsPerPage);

  // Client sends page number, convert that to an index and sanitize it within page bounds.
  const size_t pageIndex = std::max(size_t{0}, std::min(pages.size(), size_t{command.page - 1}));

  protocol::RanchCommandSearchStallionOK response{
    .page = static_cast<uint32_t>(pageIndex + 1),
    .pageCount = static_cast<uint32_t>(pages.size())};

  if (not pages.empty())
  {
    const auto& page = pages[pageIndex];
    for (const auto& registration : page)
    {
      const auto horseRecord = _serverInstance.GetDataDirector().GetHorse(
        registration.horseUid);
      const auto stallionRecord = _serverInstance.GetDataDirector().GetStallion(
        registration.stallionUid);

      if (not horseRecord || not stallionRecord)
        continue;

      auto& protocolStallion = response.stallions.emplace_back();
      horseRecord.Immutable([&protocolStallion](const data::Horse& horse)
      {
        protocolStallion.uid = horse.uid();
        protocolStallion.tid = horse.tid();
        protocolStallion.name = horse.name();
        protocolStallion.grade = static_cast<uint8_t>(horse.grade());

        protocol::BuildProtocolHorseParts(protocolStallion.parts, horse.parts);
        protocol::BuildProtocolHorseAppearance(protocolStallion.appearance, horse.appearance);
        protocol::BuildProtocolHorseStats(protocolStallion.stats, horse.stats);

        protocolStallion.pregnancyChance = horse.breedingCount();
        protocolStallion.heritability = 0;
        // todo: figure out unk11
        protocolStallion.unk11 = 0;
        protocolStallion.lineage = static_cast<uint8_t>(horse.lineage());
      });

      data::Uid ownerUid = data::InvalidUid;
      stallionRecord.Immutable([&protocolStallion, &ownerUid](const data::Stallion& stallion)
      {
        protocolStallion.breedFee = stallion.breedingCharge();
        protocolStallion.expiresAt = stallion.expiresAt();
        ownerUid = stallion.ownerUid();
      });

      const auto ownerRecord = _serverInstance.GetDataDirector().GetCharacter(ownerUid);
      if (ownerRecord)
      {
        ownerRecord.Immutable([&protocolStallion](const data::Character& character)
        {
          protocolStallion.owner = character.name();
        });
      }
    }
  }

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRegisterStallion(
  const ClientId clientId,
  const protocol::AcCmdCRRegisterStallion& command)
{
  const auto& clientContext = GetClientContext(clientId);

  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
      clientContext.characterUid);

  const bool isStallionRegistered = _breedingMarket.HandleRegisterStallion(
    clientContext.characterUid,
    command.horseUid,
    command.breedingFee);

  [[unlikely]] if (not isStallionRegistered)
  {
    SendRegisterStallionCancel(clientId);
    return;
  }

  // Get the current carrot balance of the character.
  int32_t carrotBalance{};
  characterRecord.Immutable([&carrotBalance](const data::Character& character)
  {
    carrotBalance = character.carrots();
  });

  protocol::AcCmdCRRegisterStallionOK response{
    .carrotBalance = carrotBalance};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::SendRegisterStallionCancel(const ClientId clientId)
{
  _commandServer.QueueCommand<protocol::RanchCommandRegisterStallionCancel>(
    clientId,
    []()
    {
      return protocol::RanchCommandRegisterStallionCancel{};
    });
}

void RanchDirector::HandleUnregisterStallion(
  const ClientId clientId,
  const protocol::AcCmdCRUnregisterStallion& command)
{
  const auto& clientContext = GetClientContext(clientId);

  const bool isStallionUnregistered = _breedingMarket.HandleUnregisterStallion(
    clientContext.characterUid,
    command.horseUid);

  [[unlikely]] if (not isStallionUnregistered)
  {
    SendUnregisterStallionCancel(clientId);
    return;
  }

  protocol::AcCmdCRUnregisterStallionOK response{};
  _commandServer.QueueCommand<decltype(response)>(clientId, [response]()
  {
    return response;
  });
}

void RanchDirector::SendUnregisterStallionCancel(const ClientId clientId)
{
  _commandServer.QueueCommand<protocol::AcCmdCRUnregisterStallionCancel>(
    clientId,
    []()
    {
      return protocol::AcCmdCRUnregisterStallionCancel{};
    });
}

void RanchDirector::HandleUnregisterStallionEstimateInfo(
  const ClientId clientId,
  const protocol::AcCmdCRUnregisterStallionEstimateInfo& command)
{
  const auto estimate = _breedingMarket.CalculateUnregisterEarnings(
    command.horseUid);
  
  [[unlikely]] if (not estimate)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRUnregisterStallionEstimateInfoCancel>(
      clientId,
      [] { return protocol::AcCmdCRUnregisterStallionEstimateInfoCancel{}; });
    return;
  }

  // todo: Figure out member1 and member4 of AcCmdCRUnregisterStallionEstimateInfoOK
  protocol::AcCmdCRUnregisterStallionEstimateInfoOK response{
    .timesMated = estimate->timesMated,
    .earnings = estimate->revenue,
    .breedingFee = estimate->breedingFee};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]() { return response; });
}

void RanchDirector::HandleCheckStallionCharge(
  const ClientId clientId,
  const protocol::AcCmdCRCheckStallionCharge& command)
{
  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
    command.horseUid);

  if (not horseRecord)
    return;

  uint32_t horseGrade = 0;
  uint32_t horseBreeds = 0;
  horseRecord->Immutable([&horseGrade, &horseBreeds](const data::Horse& horse)
  {
    horseGrade = horse.grade();
    horseBreeds = horse.breedingCount();
  });

  const auto gradeFeeRange = _breedingMarket.GetGradeFeeRange(horseGrade);

  [[unlikely]] if (not gradeFeeRange)
  {
    protocol::AcCmdCRCheckStallionChargeOK response{
      .hasFailed = true};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response] { return response; });
    return;
  }

  // Validate and return breeding charge information
  protocol::AcCmdCRCheckStallionChargeOK response{
    .hasFailed = false,
    .minFee = gradeFeeRange->min,
    .maxFee = gradeFeeRange->max,
    .breedCount = horseBreeds,
    .member5 = 0};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

bool RanchDirector::HandleTryBreeding(
  const ClientId clientId,
  const protocol::AcCmdCRTryBreeding& command)
{
  auto& clientContext = GetClientContext(clientId);
  auto& dataDirector = GetServerInstance().GetDataDirector();

  // Hard cancel (resultCode 0, i.e. not the consolation path) for validation failures,
  // so the client doesn't hang.
  using CancelReason = protocol::RanchCommandTryBreedingCancel::CancelReason;
  const auto sendBreedingCancel = [this, clientId](CancelReason reason)
  {
    const protocol::RanchCommandTryBreedingCancel cancel{.resultCode = reason};
    _commandServer.QueueCommand<protocol::RanchCommandTryBreedingCancel>(
      clientId, [cancel]() { return cancel; });
  };

  const auto mareRecord = dataDirector.GetHorseCache().Get(command.mareUid);
  const auto stallionRecord = dataDirector.GetHorseCache().Get(command.stallionUid);
  if (not mareRecord || not stallionRecord)
  {
    spdlog::warn("TryBreeding: mare {} or stallion {} not found",
      command.mareUid, command.stallionUid);
    sendBreedingCancel(CancelReason::GenericError);
    clientContext.tryBreedingDeferAttempts = 0;
    return false;
  }

  if (not GetServerInstance().GetGenetics().IsAncestryResident(
    command.mareUid, command.stallionUid))
  {
    if (++clientContext.tryBreedingDeferAttempts < MaxTryBreedingDeferAttempts)
      return true;

    spdlog::warn(
      "TryBreeding: ancestry of mare {} and stallion {} still incomplete after {} attempts, "
      "breeding with the records at hand",
      command.mareUid, command.stallionUid, MaxTryBreedingDeferAttempts);
  }
  clientContext.tryBreedingDeferAttempts = 0;

  // The stallion must be registered in the breeding market.
  const auto stallionData = _breedingMarket.GetStallionData(command.stallionUid);
  if (not stallionData)
  {
    spdlog::warn("TryBreeding: stallion {} is not registered in the breeding market",
      command.stallionUid);
    sendBreedingCancel(CancelReason::StallionNotFound);
    return false;
  }

  // Charge the breeding fee.
  const auto characterRecord = dataDirector.GetCharacter(clientContext.characterUid);
  bool charged = false;
  bool sufficientHorseSlots = false;
  characterRecord.Mutable([&charged, &stallionData, &sufficientHorseSlots](data::Character& character)
  {
    // Check if this character has enough space for a new horse
    
    // Horses in inventory + current mount
    size_t currentHorseCount = character.horses().size() + 1;
    if (currentHorseCount + 1 > character.horseSlotCount())
      return;
    sufficientHorseSlots = true;

    const auto fee = static_cast<int32_t>(stallionData->breedingCharge);
    if (character.carrots() < fee)
      return;
    character.carrots() = character.carrots() - fee;
    charged = true;
  });

  if (not sufficientHorseSlots)
  {
    spdlog::warn("TryBreeding: character {} has insufficient horse slots",
      clientContext.characterUid, stallionData->breedingCharge);
    sendBreedingCancel(CancelReason::InsufficientHorseSlots);
    return false;
  }

  if (not charged)
  {
    spdlog::warn("TryBreeding: character {} cannot afford breeding fee {}",
      clientContext.characterUid, stallionData->breedingCharge);
    sendBreedingCancel(CancelReason::InsufficientBalance);
    return false;
  }

  // Read the stallion grade and breeding count, and the player's own mare's charm,
  // needed for the success roll.
  uint32_t stallionGrade = 0;
  uint32_t stallionBreedingCount = 0;
  stallionRecord->Immutable([&stallionGrade, &stallionBreedingCount](const data::Horse& stallion)
  {
    stallionGrade = stallion.grade();
    stallionBreedingCount = stallion.breedingCount();
  });

  uint32_t mareCharm = 0;
  mareRecord->Immutable([&mareCharm](const data::Horse& mare)
  {
    mareCharm = mare.mountCondition.charm();
  });

  const protocol::BreedingBonus bonus = RollBreedingBonus(stallionGrade);
  const uint32_t successRate = CalculateBreedingSuccessRate(
    stallionGrade, stallionBreedingCount, command.mareUid, mareCharm, bonus);

  std::uniform_int_distribution<uint32_t> successRoll(1, 100);
  const bool success = successRoll(server::util::GetRandomEngine()) <= successRate;

  if (not success)
  {
    spdlog::info("TryBreeding: failed (grade={}, count={}, rate={}%)",
      stallionGrade, stallionBreedingCount, successRate);
  }
  else
  {
    spdlog::info("TryBreeding: succeeded (grade={}, count={}, rate={}%)",
      stallionGrade, stallionBreedingCount, successRate);
  }

  const auto applyBreedingAttemptUpdates = [&]()
  {
    mareRecord->Mutable([success](data::Horse& mare)
    {
      mare.breedingCombo() = success ? mare.breedingCombo() + 1 : 0;
    });

    // The stallion's lifetime and market counters advance for any paid attempt.
    stallionRecord->Mutable([](data::Horse& stallion)
    {
      stallion.breedingCount() = stallion.breedingCount() + 1;
    });

    if (const auto stallionDbRecord = dataDirector.GetStallionCache().Get(stallionData->stallionUid))
    {
      stallionDbRecord->Mutable([](data::Stallion& stallion)
      {
        stallion.timesMated() = stallion.timesMated() + 1;
      });
    }
  };

  if (success)
  {
    protocol::RanchCommandTryBreedingOK response{};
    const data::Uid foalUid = CreateBredFoal(clientId, clientContext, command, bonus, response);

    characterRecord.Mutable([foalUid, &response](data::Character& character)
    {
      character.horses().emplace_back(foalUid);
      response.carrots = character.carrots();
    });

    clientContext.maturingFoals.emplace(
      foalUid, data::Clock::now() + HorseSystem::FoalGrowUpDuration);

    applyBreedingAttemptUpdates();

    spdlog::info("TryBreeding: created foal {}", foalUid);

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]() { return response; });
    return false;
  }

  applyBreedingAttemptUpdates();

  clientContext.hasPendingFailureCard = true;
  clientContext.pendingFailureCardSpend = stallionData->breedingCharge;

  protocol::RanchCommandTryBreedingCancel response{
    .resultCode = CancelReason::ShowBreedingFailureCards};
  characterRecord.Immutable([&response](const data::Character& character)
  {
    response.carrots = character.carrots();
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  return false;
}

protocol::BreedingBonus RanchDirector::RollBreedingBonus(const uint32_t stallionGrade)
{
  const auto& breedingRegistry = GetServerInstance().GetBreedingRegistry();
  const auto& smallBand = breedingRegistry.GetSmallGradeBonusBand();
  const auto& bigBand = breedingRegistry.GetBigGradeBonusBand();

  const bool isSmall = stallionGrade >= smallBand.minGrade && stallionGrade <= smallBand.maxGrade;
  const bool isBig = stallionGrade >= bigBand.minGrade && stallionGrade <= bigBand.maxGrade;
  if (not isSmall && not isBig)
    return {};

  // Roll whether a bonus activates at all.
  const int32_t activationChance = isSmall ? smallBand.activationChance : bigBand.activationChance;
  std::uniform_int_distribution<int32_t> activationRoll(1, 100);
  if (activationRoll(server::util::GetRandomEngine()) > activationChance)
    return {};

  // Build the selection weights for the active grade band.
  const auto& entries = breedingRegistry.GetBonusEntries();
  std::vector<int32_t> weights;
  weights.reserve(entries.size());
  int32_t weightSum = 0;
  for (const auto& entry : entries)
  {
    const int32_t weight = isSmall ? entry.ratioSmall : entry.ratioBig;
    weights.push_back(weight);
    weightSum += weight;
  }

  if (weightSum <= 0)
    return {};

  std::discrete_distribution<size_t> bonusDist(weights.begin(), weights.end());
  const auto& selected = entries[bonusDist(server::util::GetRandomEngine())];

  spdlog::info("TryBreeding: rolled bonus id {} (type {}, value {}) for grade {} ({} band)",
    selected.id, selected.type, selected.value, stallionGrade, isSmall ? "small" : "big");

  return protocol::BreedingBonus{
    .id = selected.id,
    .type = selected.type,
    .value = selected.value};
}

uint32_t RanchDirector::CalculateBreedingSuccessRate(
  const uint32_t stallionGrade,
  const uint32_t stallionBreedingCount,
  const data::Uid mareUid,
  const uint32_t mareCharm,
  const protocol::BreedingBonus& bonus)
{
  const auto& horseRegistry = GetServerInstance().GetHorseRegistry();
  const auto& params = GetServerInstance().GetBreedingRegistry().GetBreedingParams();

  // Base success rate comes from the stallion grade (horses.yaml -> grades.pregnantValue).
  int32_t rate = params.minSuccessRate;
  if (const auto* gradeInfo = horseRegistry.GetGradeInfo(stallionGrade))
    rate = gradeInfo->pregnantValue;

  // Each prior breeding lowers the rate, floored at the configured minimum.
  rate -= static_cast<int32_t>(stallionBreedingCount) * params.successDecayPerBreeding;
  rate = std::max(rate, params.minSuccessRate);

  // A type-0 bonus increases the pregnancy success rate.
  if (bonus.type == 0)
    rate += static_cast<int32_t>(bonus.value);

  // The player's own mare's charm milestones each add to the success rate.
  if (mareCharm >= HorseSystem::CalculateFriendlinessCharmThreshold(
    mareUid, HorseSystem::CareAmendsCategory::CharmPoint, 1))
    rate += 5;
  if (mareCharm >= HorseSystem::CalculateFriendlinessCharmThreshold(
    mareUid, HorseSystem::CareAmendsCategory::CharmPoint, 2))
    rate += 10;

  return static_cast<uint32_t>(std::clamp(rate, 0, 100));
}

data::Uid RanchDirector::CreateBredFoal(
  const ClientId clientId,
  const ClientContext& clientContext,
  const protocol::AcCmdCRTryBreeding& command,
  const protocol::BreedingBonus& bonus,
  protocol::RanchCommandTryBreedingOK& response)
{
  auto& serverInstance = GetServerInstance();
  auto& dataDirector = serverInstance.GetDataDirector();
  auto& genetics = serverInstance.GetGenetics();

  // A fertility-peak bonus (type 1) adds to the foal's grade; genetics owns the rest.
  const uint32_t gradeBonus = bonus.type == 1 ? bonus.value : 0;

  const auto foalRecord = dataDirector.CreateHorse();
  data::Uid foalUid = data::InvalidUid;

  foalRecord.Mutable([&](data::Horse& foal)
  {
    genetics.CreateFoal(foal, command.mareUid, command.stallionUid, gradeBonus);
    foalUid = foal.uid();

    // Populate the response from the freshly bred foal.
    response.item = protocol::Item{
      .uid = foal.uid(),
      .tid = foal.tid(),
      .expiresAt = 0,
      .count = 1};
    response.grade = static_cast<uint8_t>(foal.grade());
    protocol::BuildProtocolHorseParts(response.parts, foal.parts);
    protocol::BuildProtocolHorseAppearance(response.appearance, foal.appearance);
    protocol::BuildProtocolHorseStats(response.stats, foal.stats);
    response.breedingBonus = bonus;
    response.tendency = static_cast<uint8_t>(foal.tendency());
    response.potentialType = static_cast<uint8_t>(foal.potential.type());
    response.lineage = static_cast<uint8_t>(foal.lineage());
    response.emblemId = static_cast<uint16_t>(foal.emblemUid());
  });

  // Register the freshly bred foal with the ranch and spawn it for everyone
  // present (the owner included, since it isn't on their ranch view yet).
  AddRanchHorse(clientContext.characterUid, foalUid);

  protocol::AcCmdRCAddIdleMountInfoNotify addNotify{};
  addNotify.horse.horseOid =
    _ranches[clientContext.characterUid].tracker.GetHorseOid(foalUid);
  foalRecord.Immutable([&addNotify](const data::Horse& horse)
  {
    protocol::BuildProtocolHorse(addNotify.horse.horse, horse);
  });

  if (clientContext.visitingRancherUid == clientContext.characterUid)
  {
    for (const ClientId& ranchClientId : _ranches[clientContext.characterUid].clients)
    {
      _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
        ranchClientId,
        [addNotify]()
        {
          return addNotify;
        });
    }
  }
  else
  {
    _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
      clientId,
      [addNotify]()
      {
        return addNotify;
      });

    const protocol::AcCmdRCMobDead mobDead{.mobOid = addNotify.horse.horseOid};
    _commandServer.QueueCommand<protocol::AcCmdRCMobDead>(
      clientId,
      [mobDead]()
      {
        return mobDead;
      });
  }

  return foalUid;
}

void RanchDirector::HandleBreedingAbandon(
  const ClientId clientId,
  const protocol::AcCmdCRBreedingAbandon& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid);

  // Check if character owns the horse
  bool hasFoal = false;
  characterRecord.Immutable(
    [&hasFoal, foalUid = command.foalUid](const data::Character& character)
    {
      hasFoal = std::ranges::contains(character.horses(), foalUid);
    });

  const protocol::AcCmdCRBreedingAbandonCancel cancel{};
  if (not hasFoal)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingAbandonCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  // Check if the horse is a foal
  bool isFoal = false;
  GetServerInstance().GetDataDirector().GetHorse(command.foalUid).Immutable(
    [&isFoal](const data::Horse& horse)
    {
      // Check if character owns the horse
      isFoal = horse.type() == data::Horse::Type::Foal;
    });

  if (not isFoal)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingAbandonCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  ReturnHorseToNature(
    clientContext.characterUid,
    command.foalUid,
    clientContext.userName,
    true);

  const protocol::AcCmdCRBreedingAbandonOK response{};
  _commandServer.QueueCommand<protocol::AcCmdCRBreedingAbandonOK>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleBreedingWishlist(
  const ClientId clientId,
  const protocol::AcCmdCRBreedingWishlist&)
{
  const auto& clientContext = GetClientContext(clientId);

  std::vector<data::Uid> wishlist{};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&wishlist](const data::Character& character)
    {
      wishlist = std::vector<data::Uid>{
        character.breedingWishlist().cbegin(),
        character.breedingWishlist().cend()};
    });

  const auto& horseRecords = GetServerInstance().GetDataDirector().GetHorseCache().Get(wishlist);
  if (not horseRecords.has_value())
  {
    const protocol::AcCmdCRBreedingWishlistCancel cancel{};
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingWishlistCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  protocol::AcCmdCRBreedingWishlistOK response{};
  using FavouritedStallion = protocol::AcCmdCRBreedingWishlistOK::FavouritedStallion;

  size_t count = 0;
  for (const auto& horseRecord : *horseRecords)
  {
    // Max 8 stallions in a wishlist
    if (count >= 8)
      break;

    horseRecord.Immutable([this, &response](const data::Horse& horse)
    {
      auto& favouritedStallion = response.wishlist.emplace_back(FavouritedStallion{
        .uid = horse.uid(),
        .tid = horse.tid(),
        .grade = static_cast<uint8_t>(horse.grade()),
        .name = horse.name(),
        .heritability = 0, // Keep this 0, the client automatically derives it
        .breedingCount = horse.breedingCount(),
        .unk7 = 0,
        .unk8 = 0,
        .registrationEnded = true,
        .unk10 = 0,
        .lineage = static_cast<uint8_t>(horse.lineage())
      });

      protocol::BuildProtocolHorseStats(favouritedStallion.stats, horse.stats);
      protocol::BuildProtocolHorseParts(favouritedStallion.parts, horse.parts);
      protocol::BuildProtocolHorseAppearance(favouritedStallion.appearance, horse.appearance);

      // Check if this horse is a stallion, else we are done with this horse
      const auto& stallionDataResult = _breedingMarket.GetStallionData(horse.uid());
      if (not stallionDataResult.has_value())
        return;
      
      const BreedingMarket::StallionData& stallionData = stallionDataResult.value();
      favouritedStallion.registrationEnded = false;
      favouritedStallion.breedingFee = stallionData.breedingCharge;
      
      data::Uid ownerUid{data::InvalidUid};
      GetServerInstance().GetDataDirector().GetStallion(stallionData.stallionUid).Immutable(
        [&favouritedStallion, &ownerUid](const data::Stallion& stallion)
        {
          ownerUid = stallion.ownerUid();
          favouritedStallion.expiresAt = util::TimePointToAliciaTime(stallion.expiresAt());
        });

      GetServerInstance().GetDataDirector().GetCharacter(ownerUid).Immutable(
        [&favouritedStallion](const data::Character& character)
        {
          favouritedStallion.ownerName = character.name();
        });
    });

    count++;
  }

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleBreedingFailureCard(
  const ClientId clientId,
  const protocol::AcCmdCRBreedingFailureCard&)
{
  auto& clientContext = GetClientContext(clientId);

  // Only show the card if there's a pending failure card from breeding
  [[unlikely]] if (not clientContext.hasPendingFailureCard)
    return;

  // Roll the card type (Chance/yellow vs Normal/red) now that the client is asking for it,
  // and remember it so the subsequent Choose draws from the matching reward table.
  const auto& params = GetServerInstance().GetBreedingRegistry().GetBreedingParams();
  std::uniform_int_distribution<int32_t> cardRoll(1, 100);
  clientContext.pendingCardType = cardRoll(server::util::GetRandomEngine()) <= params.chanceCardChance
    ? protocol::BreedingFailureCardType::Yellow
    : protocol::BreedingFailureCardType::Red;

  protocol::AcCmdCRBreedingFailureCardOK response{
    .cardType = clientContext.pendingCardType};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]
    {
      return response;
    });
}

void RanchDirector::HandleBreedingFailureCardChoose(
  const ClientId clientId,
  const protocol::AcCmdCRBreedingFailureCardChoose& command)
{
  spdlog::info("BreedingFailureCardChoose: statusOrFlag = {}", command.statusOrFlag);

  auto& clientContext = GetClientContext(clientId);

  // Reward grade scales with the fee paid for the failed breeding that earned this card.
  const uint32_t moneySpent = clientContext.pendingFailureCardSpend;
  const auto& probEntry = GetServerInstance().GetBreedingRegistry().GetFailureCardProb(moneySpent);

  std::uniform_int_distribution<int> gradeDist(1, 100);
  int gradeRoll = gradeDist(server::util::GetRandomEngine());

  int rewardGrade = 0;
  if (gradeRoll <= probEntry.probA) {
    rewardGrade = 0;
  } else if (gradeRoll <= probEntry.probA + probEntry.probB) {
    rewardGrade = 1;
  } else {
    rewardGrade = 2;
  }

  // Use the card type that was already determined in HandleBreedingFailureCard
  const bool isChanceCard = clientContext.pendingCardType == protocol::BreedingFailureCardType::Yellow;

  auto& breedingRegistry = GetServerInstance().GetBreedingRegistry();

  uint32_t rewardId = 0;
  const registry::FailureCardReward* rewardData = nullptr;

  if (isChanceCard) {
    const auto* gradeRange = breedingRegistry.GetChanceCardGradeRange(rewardGrade);
    if (gradeRange)
    {
      std::uniform_int_distribution<uint32_t> chanceDist(gradeRange->minId, gradeRange->maxId);
      rewardId = chanceDist(server::util::GetRandomEngine());
      rewardData = breedingRegistry.GetChanceCardReward(rewardId);
    }
  } else {
    const auto* gradeRange = breedingRegistry.GetNormalCardGradeRange(rewardGrade);
    if (gradeRange)
    {
      std::uniform_int_distribution<uint32_t> normalDist(gradeRange->minId, gradeRange->maxId);
      rewardId = normalDist(server::util::GetRandomEngine());
      rewardData = breedingRegistry.GetNormalCardReward(rewardId);
    }
  }

  static const registry::FailureCardReward fallbackReward = {45001, 1, 120};
  if (!rewardData) {
    rewardData = &fallbackReward;
  }

  data::Uid itemUid{data::InvalidUid};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [this, &itemUid, &rewardData](data::Character& character)
    {
      character.carrots() += rewardData->gameMoney;
      itemUid = GetServerInstance().GetItemSystem().AddItem(
        character,
        rewardData->itemTid,
        rewardData->itemCount);
    });

  protocol::AcCmdCRBreedingFailureCardChooseOK response{
    .isChanceCard = isChanceCard,
    .rewardId = rewardId,
    .member4 = {},
    .rewardedCarrots = rewardData->gameMoney};

  GetServerInstance().GetDataDirector().GetItem(itemUid).Immutable(
    [&response](const data::Item& item)
    {
      protocol::BuildProtocolItem(response.item, item);
    });

  spdlog::info("BreedingFailureCard: {} CARD (Grade {})! MoneySpent: {}, GradeRoll: {}, RewardId {}, gave {} carrots + item {} x{}",
    isChanceCard ? "CHANCE (YELLOW)" : "NORMAL (RED)",
    rewardGrade, moneySpent, gradeRoll, rewardId,
    rewardData->gameMoney, rewardData->itemTid, rewardData->itemCount);

  // Clear the pending card flag after claiming
  clientContext.hasPendingFailureCard = false;

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleCmdAction(
  ClientId clientId,
  const protocol::AcCmdCRRanchCmdAction& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];

  const auto characterOid = ranchInstance.tracker.GetCharacter(
    clientContext.characterUid).oid;

  if (not IsValidRanchCmdAction(command, characterOid))
  {
    spdlog::warn(
      "Character {} sent an invalid ranch action {:#x} with a body of {} bytes",
      clientContext.characterUid,
      command.actionId,
      command.body.size());
    return;
  }

  protocol::RanchCommandRanchCmdActionNotify notify{
    .senderOid = characterOid,
    .actionId = command.actionId,
    .body = command.body};

  for (const auto& ranchClient : ranchInstance.clients)
  {
    // The client that sent the action already performed it.
    if (ranchClient == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClient,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::HandleMissionEvent(
  const ClientId clientId,
  const protocol::AcCmdRCMissionEvent& command)
{
  // The other events are of no interest on the ranch.
  if (command.event != protocol::AcCmdRCMissionEvent::MissionEvent::EVENT_CALL_NPC)
    return;

  // The first value is the OID of the caller, which the herd knows on its own.
  const auto& clientContext = GetClientContext(clientId);
  _ranches[clientContext.visitingRancherUid].herd.CallHorse(
    clientId,
    static_cast<tracker::Oid>(command.val2));
}

void RanchDirector::HandleMountGroupForce(
  const ClientId clientId,
  const protocol::AcCmdCRMountGroupForce& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto horseUids = GetOwnedHorses(clientContext.characterUid);
  const auto* groupForce = GetServerInstance().GetHorseRegistry().GetGroupForce(
    command.groupForce);

  if (not groupForce || not IsGroupForceAvailable(*groupForce, CountTendencies(horseUids)))
  {
    _commandServer.QueueCommand<protocol::AcCmdCRMountGroupForceCancel>(
      clientId,
      []()
      {
        return protocol::AcCmdCRMountGroupForceCancel{};
      });
    return;
  }

  for (const auto horseUid : horseUids)
  {
    const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(horseUid);
    if (not horseRecord)
      continue;

    horseRecord->Mutable([groupForce](data::Horse& horse)
    {
      horse.spirit() = IsAffectedByGroupForce(*groupForce, horse.tendency())
        ? groupForce->id
        : 0;
    });
  }

  const auto ranchIter = _ranches.find(clientContext.characterUid);
  if (ranchIter != _ranches.end())
    RefreshHerdTraits(clientContext.characterUid, ranchIter->second);

  // Todo: Limit how often the group force can be changed.
  _commandServer.QueueCommand<protocol::AcCmdCRMountGroupForceOK>(
    clientId,
    []()
    {
      return protocol::AcCmdCRMountGroupForceOK{};
    });
}

void RanchDirector::HandleRanchStuff(
  ClientId clientId,
  const protocol::RanchCommandRanchStuff& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  if (not characterRecord)
  {
    throw std::runtime_error(
      std::format("Character [{}] not available", clientContext.characterUid));
  }

  protocol::RanchCommandRanchStuffOK response{
    command.eventId,
    command.value};

  // Todo: needs validation
  characterRecord.Mutable([&command, &response](data::Character& character)
  {
    character.carrots() += command.value;
    response.totalMoney = character.carrots();
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]
    {
      return response;
    });
}

void RanchDirector::HandleUpdateBusyState(
  ClientId clientId,
  const protocol::RanchCommandUpdateBusyState& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  auto& ranchCharacter = ranchInstance.tracker.GetCharacter(clientContext.characterUid);

  const protocol::RanchCommandUpdateBusyStateNotify response {
    .characterUid = clientContext.characterUid,
    .busyState = ranchCharacter.busyState = command.busyState};

  for (auto ranchClientId : ranchInstance.clients)
  {
    // Do not broadcast to self.
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(response)>(
      ranchClientId,
      [response]()
      {
        return response;
      });
  }
}



void RanchDirector::HandleUpdateMountNickname(
  ClientId clientId,
  const protocol::AcCmdCRUpdateMountNickname& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // Collect the owned horses by the user's character.
  std::vector<data::Uid> ownedHorses;
  characterRecord.Mutable([&ownedHorses](data::Character& character)
  {
    ownedHorses.emplace_back(character.mountUid());
    std::ranges::copy(character.horses(), std::back_inserter(ownedHorses));
  });

  const bool isHorseOwned = std::ranges::contains(ownedHorses, command.horseUid);
  if (not isHorseOwned)
  {
    SendUpdateMountNicknameCancel(
      clientId,
      protocol::HorseNicknameUpdateError::ServerError);
    return;
  }

  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorse(
    command.horseUid);
  if (not horseRecord)
  {
    SendUpdateMountNicknameCancel(
      clientId,
      protocol::HorseNicknameUpdateError::ServerError);
    return;
  }

  const bool isNameValid = locale::IsNameValid(command.name);
  const auto moderationVerdict = _serverInstance.GetModerationSystem().Moderate(
    command.name);

  if (not isNameValid || moderationVerdict.isPrevented)
  {
    SendUpdateMountNicknameCancel(
      clientId,
      protocol::HorseNicknameUpdateError::InvalidNickname);
    return;
  }

  bool requireItem = true;
  horseRecord.Immutable([&requireItem](const data::Horse& horse)
  {
    // If the horse name is empty we do not require item to rename the horse.
    // This only applies for prologue.
    requireItem = not horse.name().empty();
  });

  uint32_t remainingItemCount = 0;

  if (requireItem)
  {
    bool itemConsumed = false;
    characterRecord.Mutable([this, &itemConsumed, &remainingItemCount](data::Character& character)
    {
      constexpr data::Tid HorseRenameItemTid = 45003;

      // todo: To reconsider, the client sends us UID of the item that was used
      //       to rename the horse. This would allow us to not remember `HorseRenameItemTid` and
      //       to use the item UID to find the item.

      const auto consumeResult = GetServerInstance().GetItemSystem().ConsumeItem(
        character, HorseRenameItemTid, 1);
      itemConsumed = consumeResult.itemConsumed;
      remainingItemCount = consumeResult.remainingItemCount;
    });

    if (not itemConsumed)
    {
      SendUpdateMountNicknameCancel(
        clientId,
        protocol::HorseNicknameUpdateError::NoHorseRenameItem);
    }
  }

  protocol::AcCmdRCUpdateMountInfoNotify notify{
    .characterUid = clientContext.characterUid};

  std::string currentName{};
  horseRecord.Mutable(
    [&notify, &currentName, horseName = command.name](data::Horse& horse)
    {
      currentName = horse.name();
      horse.name() = horseName;
      protocol::BuildProtocolHorse(notify.horse, horse);
    });

  {
    const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;
    spdlog::info("User '{}' changed the name of a horse ({}) from '{}' to '{}'",
      userName,
      command.horseUid,
      currentName,
      command.name);
  }

  protocol::AcCmdCRUpdateMountNicknameOK response{
    .horseUid = command.horseUid,
    .nickname = command.name,
    .itemUid = command.itemUid,
    .itemCount = remainingItemCount};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  for (const ClientId& ranchClientId : _ranches[clientContext.visitingRancherUid].clients)
  {
    // Prevent broadcast to self.
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::SendUpdateMountNicknameCancel(
  const ClientId clientId,
  const protocol::HorseNicknameUpdateError reason)
{
  _commandServer.QueueCommand<protocol::AcCmdCRUpdateMountNicknameCancel>(
      clientId,
      [reason]()
      {
        return protocol::AcCmdCRUpdateMountNicknameCancel{
          .error = reason};
      });
}

void RanchDirector::HandleRequestStorage(
  ClientId clientId,
  const protocol::AcCmdCRRequestStorage& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRRequestStorageOK response{
    .category = command.category,
    .page = command.page};

  const bool showPurchases = command.category == protocol::AcCmdCRRequestStorage::Category::Purchases;

  // Fill the stored items, either from the purchase category or the gift category.

  characterRecord.Immutable(
    [this, showPurchases, page = static_cast<size_t>(command.page), &response](
      const data::Character& character) mutable
    {
      const auto storedItemRecords = GetServerInstance().GetDataDirector().GetStorageItemCache().Get(
        showPurchases ? character.purchases() : character.gifts());
      if (not storedItemRecords || storedItemRecords->empty())
        return;

      const auto pagination = std::views::chunk(*storedItemRecords, 5);
      page = std::max(std::min(page - 1, pagination.size() - 1), size_t{0});

      response.pageCountAndNotification = static_cast<uint16_t>(
        pagination.size() << 2);

      protocol::BuildProtocolStorageItems(response.storedItems, pagination[page]);
    });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleGetItemFromStorage(
  ClientId clientId,
  const protocol::AcCmdCRGetItemFromStorage& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  bool isStorageItemValid = true;

  // Try to remove the storage item from the character.
  characterRecord.Mutable(
    [&isStorageItemValid, storageItemUid = command.storageItemUid](
      data::Character& character)
    {
      // The stored item is either a gift or a purchase.

      const auto storedGiftIter = std::ranges::find(character.gifts(), storageItemUid);
      if (storedGiftIter != character.gifts().cend())
      {
        character.gifts().erase(storedGiftIter);
        return;
      }

      const auto storedPurchaseIter = std::ranges::find(character.purchases(), storageItemUid);
      if (storedPurchaseIter != character.purchases().cend())
      {
        character.purchases().erase(storedPurchaseIter);
        return;
      }

      isStorageItemValid = false;
    });

  const auto storageItemRecord = GetServerInstance().GetDataDirector().GetStorageItemCache().Get(
      command.storageItemUid);
  if (isStorageItemValid)
    isStorageItemValid = storageItemRecord.has_value();

  // If the stored item is invalid cancel the takeout.
  if (not isStorageItemValid)
  {
    protocol::AcCmdCRGetItemFromStorageCancel response{
      .storageItemUid = command.storageItemUid,
      .status = 0};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  protocol::AcCmdCRGetItemFromStorageOK response{
    .storageItemUid = command.storageItemUid};

  std::vector<data::StorageItem::Item> collectedItems;
  int32_t collectedCarrots{};

  storageItemRecord->Immutable(
    [&collectedItems, &collectedCarrots](const data::StorageItem& storedItem)
    {
      collectedItems = storedItem.items();
      collectedCarrots = storedItem.carrots();
    });

  characterRecord.Mutable(
    [this, &collectedItems, &collectedCarrots, &response](data::Character& character)
    {
      // Add the collected items.
      std::vector<data::Uid> itemUids;
      for (const auto& collectedItem : collectedItems)
      {
        const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(
          collectedItem.tid);
        if (not itemTemplate)
          continue;

        auto itemUid = data::InvalidUid;
        if (itemTemplate->type == registry::Item::Type::Temporary)
        {
          itemUid = _serverInstance.GetItemSystem().AddItem(
            character,
            collectedItem.tid,
            collectedItem.duration);
        }
        else
        {
          itemUid = _serverInstance.GetItemSystem().AddItem(
            character,
            collectedItem.tid,
            collectedItem.count);
        }

        itemUids.emplace_back(itemUid);
      }

      const auto itemRecords = _serverInstance.GetDataDirector().GetItemCache().Get(itemUids);
      protocol::BuildProtocolItems(response.items, *itemRecords);

      // Add the collected carrots.
      character.carrots() += collectedCarrots;
      response.updatedCarrots = character.carrots();
    });

  GetServerInstance().GetDataDirector().GetStorageItemCache().Delete(
    response.storageItemUid);

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestNpcDressList(
  ClientId clientId,
  const protocol::RanchCommandRequestNpcDressList& requestNpcDressList)
{
  protocol::RanchCommandRequestNpcDressListOK response{
    .unk0 = requestNpcDressList.unk0,
    .dressList = {
    protocol::Item{
      .uid = 0xFFF,
      .tid = 10164,
      .count = 1}} // TODO: Fetch dress list from somewhere
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleWearEquipment(
  ClientId clientId,
  const protocol::AcCmdCRWearEquipment& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  bool isValidItem = false;
  bool isValidHorse = false;
  std::vector<data::Uid> equippedItemUids;
  std::vector<data::Uid> unequippedItemUids;

  characterRecord.Immutable([&isValidItem, &isValidHorse, &command](
    const data::Character& character)
  {
    isValidItem = std::ranges::contains(
      character.inventory(), command.equipmentUid);
    isValidHorse = std::ranges::contains(
      character.horses(), command.equipmentUid);
  });

  if (isValidHorse)
  {
    const data::Uid equippedHorseUid = command.equipmentUid;
    auto previousHorseUid = data::InvalidUid;
    characterRecord.Mutable([&equippedHorseUid, &previousHorseUid](data::Character& character)
    {
      const bool isHorseAlreadyMounted = character.mountUid() == equippedHorseUid;
      if (isHorseAlreadyMounted)
        return;

      previousHorseUid = character.mountUid();

      // Add the mount back to the horse list.
      character.horses().emplace_back(character.mountUid());
      character.mountUid() = equippedHorseUid;

      // Remove the new mount from the horse list.
      character.horses().erase(
        std::ranges::find(character.horses(), equippedHorseUid));
    });

    // The clients put the previous mount in the place of the new one, along with its OID.
    const auto ranchIter = _ranches.find(clientContext.characterUid);
    if (previousHorseUid != data::InvalidUid
      && ranchIter != _ranches.end()
      && ranchIter->second.tracker.ReplaceHorse(equippedHorseUid, previousHorseUid))
    {
      ranchIter->second.herd.ReplaceHorse(equippedHorseUid, previousHorseUid);
      RefreshHerdTraits(clientContext.characterUid, ranchIter->second);
    }
  }
  else if (isValidItem)
  {
    const data::Uid equippedItemUid = command.equipmentUid;
    auto equippedItemTid = data::InvalidTid;

    const auto equippedItemRecord = _serverInstance.GetDataDirector().GetItem(
      equippedItemUid);
    equippedItemRecord.Immutable([&equippedItemTid](const data::Item& item)
    {
      equippedItemTid = item.tid();
    });

    // Determine whether the newly equipped item is valid and can be equipped.
    const auto equippedItemTemplate = _serverInstance.GetItemRegistry().GetItem(
      equippedItemTid);

    if (not equippedItemTemplate.has_value())
    {
      throw std::runtime_error("Tried equipping item which is not recognized by the server");
    }

    if (not equippedItemTemplate->characterPartInfo.has_value()
      && not equippedItemTemplate->mountPartInfo.has_value())
    {
      throw std::runtime_error("Tried equipping item which is not a valid character or mount equipment");
    }

    characterRecord.Mutable(
      [this, &equippedItemTemplate, &equippedItemUid, &unequippedItemUids](
      data::Character& character)
    {
      const bool isCharacterEquipment = equippedItemTemplate->characterPartInfo.has_value();
      const bool isMountEquipment = equippedItemTemplate->mountPartInfo.has_value();

      // Retrieve the current equipment UIDs.
      std::vector<data::Uid> equipmentUids = character.characterEquipment();

      // Determine which equipment is to be replaced by the newly equipped item.
      std::vector<data::Uid> equipmentToReplace;
      const auto equipmentRecords = _serverInstance.GetDataDirector().GetItemCache().Get(
        equipmentUids);

      for (const auto& equipmentRecord : *equipmentRecords)
      {
        auto equipmentUid{data::InvalidUid};
        auto equipmentTid{data::InvalidTid};
        equipmentRecord.Immutable([&equipmentUid, &equipmentTid](const data::Item& item)
        {
          equipmentUid = item.uid();
          equipmentTid = item.tid();
        });

        // Replace equipment which occupies the same slots as the newly equipped item.
        const auto equipmentTemplate = _serverInstance.GetItemRegistry().GetItem(
          equipmentTid);

        if (isCharacterEquipment)
        {
          // Only compare character parts if the existing equipment template
          if (equipmentTemplate.has_value() && equipmentTemplate->characterPartInfo.has_value())
          {
            if (static_cast<uint32_t>(equipmentTemplate->characterPartInfo->slot)
              & static_cast<uint32_t>(equippedItemTemplate->characterPartInfo->slot))
            {
              equipmentToReplace.emplace_back(equipmentUid);
            }
          }
        }
        else if (isMountEquipment)
        {
          // Only compare mount parts if the existing equipment template
          if (equipmentTemplate.has_value() 
            && equipmentTemplate->mountPartInfo.has_value())
          {
            if (static_cast<uint32_t>(equipmentTemplate->mountPartInfo->slot)
              & static_cast<uint32_t>(equippedItemTemplate->mountPartInfo->slot))
            {
              equipmentToReplace.emplace_back(equipmentUid);
            }
          }
        }
      }

      // Remove equipment replaced with the newly equipped item.
      const auto replacedEquipment = std::ranges::remove_if(
        equipmentUids,
        [&equipmentToReplace](const data::Uid uid)
        {
          return std::ranges::contains(equipmentToReplace, uid);
        });

      // Erase them from the equipment.
      equipmentUids.erase(replacedEquipment.begin(), replacedEquipment.end());
      // Add the newly equipped item.
      equipmentUids.emplace_back(equippedItemUid);

      // Persist back into the unified character equipment list.
      character.characterEquipment = equipmentUids;

      // Remove the newly equipped item from the inventory.
      const auto equippedItemsToRemove = std::ranges::remove(
        character.inventory(), equippedItemUid);
      character.inventory().erase(equippedItemsToRemove.begin(), equippedItemsToRemove.end());

      // Add the replaced equipment back to the inventory.
      std::ranges::copy(equipmentToReplace, std::back_inserter(character.inventory()));
      unequippedItemUids = std::move(equipmentToReplace);
    });

    equippedItemUids.emplace_back(equippedItemUid);
  }

  // Make sure the equipment UID is either a valid item or a horse.
  const bool equipSuccessful = isValidItem || isValidHorse;
  if (equipSuccessful)
  {
    protocol::AcCmdCRWearEquipmentOK response{
      .itemUid = command.equipmentUid,
      .member = command.member};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });

    BroadcastEquipmentUpdate(clientId, equippedItemUids, unequippedItemUids);
    return;
  }

  protocol::AcCmdCRWearEquipmentCancel response{
    .itemUid = command.equipmentUid,
    .member = command.member};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRemoveEquipment(
  ClientId clientId,
  const protocol::AcCmdCRRemoveEquipment& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  std::vector<data::Uid> unequippedItemUids;
  characterRecord.Mutable([&command, &unequippedItemUids](data::Character& character)
  {
    // Since mount equipment is combined into characterEquipment for
    // ranch logic, only search and operate on characterEquipment.
    const auto characterEquipmentItemIter = std::ranges::find(
      character.characterEquipment(),
      command.itemUid);

    // You can't really unequip a horse. You can only switch to a different one.
    // At least in Alicia 1.0.

    // If not found in characterEquipment the item is not equipped.
    // The UID is unvalidated client input, so it must not reach the inventory.
    if (characterEquipmentItemIter == character.characterEquipment().cend())
      return;

    const auto range = std::ranges::remove(
      character.characterEquipment(), command.itemUid);
    character.characterEquipment().erase(range.begin(), range.end());

    character.inventory().emplace_back(command.itemUid);
    unequippedItemUids.emplace_back(command.itemUid);
  });

  // We really don't need to cancel the unequip. Always respond with OK.
  protocol::AcCmdCRRemoveEquipmentOK response{
    .uid = command.itemUid};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  BroadcastEquipmentUpdate(clientId, {}, unequippedItemUids);
}

void RanchDirector::HandleCreateGuild(
  const ClientId clientId,
  const protocol::RanchCommandCreateGuild& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  const bool isNameValid = locale::IsNameValid(command.name);

  const auto nameModerationVerdict = _serverInstance.GetModerationSystem().Moderate(
    command.name);
  const auto descriptionModerationVerdict = _serverInstance.GetModerationSystem().Moderate(
    command.description);

  if (not isNameValid || nameModerationVerdict.isPrevented || descriptionModerationVerdict.isPrevented)
  {
    protocol::AcCmdCRCreateGuildCancel response{
      .status = 23,
      .member2 = 0};

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  bool canCreateGuild = true;
  // todo: configurable
  constexpr int32_t GuildCost = 3000;
  characterRecord.Immutable([&canCreateGuild, GuildCost](const data::Character& character)
  {
    // Check if character has sufficient carrots
    if (character.carrots() < GuildCost)
    {
      canCreateGuild = false;
    }
  });

  // Reject the guild if its name is already taken (case-insensitive). This checks
  // all guilds on the data source, including offline ones with no members online.
  if (canCreateGuild
    && not GetServerInstance().GetDataDirector().GetDataSource().IsGuildNameUnique(command.name))
  {
    canCreateGuild = false;
  }

  // If guild cannot be created, send cancel to client
  if (not canCreateGuild)
  {
    protocol::AcCmdCRCreateGuildCancel response{
      .status = 0,
      .member2 = 0}; // TODO: Unidentified

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    
    return;
  }

  protocol::RanchCommandCreateGuildOK response{
    .uid = 0};

  const auto guildRecord = GetServerInstance().GetDataDirector().CreateGuild();
  if (not guildRecord)
  {
    throw std::runtime_error(
      std::format("Failed to create guild for user '{}'", clientContext.userName));
  }

  auto createdGuildUid = data::InvalidUid;
  guildRecord.Immutable([&createdGuildUid](const data::Guild& guild)
  {
    createdGuildUid = guild.uid();
  });

  // Claim the name, the uniqueness check above might have raced with another claim.
  const bool isNameClaimed = GetServerInstance().GetDataDirector().GetDataSource().ClaimGuildName(
    createdGuildUid,
    command.name);
  if (not isNameClaimed)
  {
    GetServerInstance().GetDataDirector().GetGuildCache().Delete(createdGuildUid);

    protocol::AcCmdCRCreateGuildCancel cancel{
      .status = 0,
      .member2 = 0}; // TODO: Unidentified

    _commandServer.QueueCommand<decltype(cancel)>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  guildRecord.Mutable([&response, command, characterUid = clientContext.characterUid](data::Guild& guild)
  {
    response.uid = guild.uid();
    // The name is claimed in the data source, keep the record consistent with it.
    guild.name = command.name;
    guild.description = command.description;
    guild.owner = characterUid;
    guild.members().emplace_back(characterUid);
  });

  characterRecord.Mutable([&response](data::Character& character)
  {
    character.carrots() -= GuildCost;
    response.updatedCarrots = character.carrots();
    character.guildUid = response.uid;
  });

  // Log for moderation
  const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;
  spdlog::info("User '{}' created a guild ({}) with the name '{}'",
    userName,
    response.uid,
    command.name);

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestGuildInfo(
  const ClientId clientId,
  const protocol::RanchCommandRequestGuildInfo&)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  auto guildUid = data::InvalidUid;
  characterRecord.Immutable([&guildUid](const data::Character& character)
  {
    guildUid = character.guildUid();
  });

  if (guildUid == data::InvalidUid)
  {
    protocol::RanchCommandRequestGuildInfoCancel response{
      .status = 2 // ERROR_FAIL_NOGUILD
    };

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  protocol::RanchCommandRequestGuildInfoOK response{};

  const auto guildRecord = GetServerInstance().GetDataDirector().GetGuild(guildUid);
  if (not guildRecord)
    throw std::runtime_error("Guild unavailable");

  guildRecord.Immutable([&response](const data::Guild& guild)
  {
    response.guildInfo = {
      .uid = guild.uid(),
      .member1 = 0,
      .member2 = 0,
      .member3 = 0,
      .memberCount = static_cast<uint8_t>(guild.members().size()),
      .member5 = 0,
      .name = guild.name(),
      .description = guild.description(),
      .inviteCooldown = 0,
      .member9 = 0,
      .member10 = 0,
      .member11 = 0};
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleWithdrawGuild(
  ClientId clientId,
  const protocol::AcCmdCRWithdrawGuildMember& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // If leave and characterUid is not self
  // If kick and characterUid is self (cannot kick self, only leave)
  using WithdrawOption = protocol::AcCmdCRWithdrawGuildMember::Option;
  if ((command.option == WithdrawOption::Leave and command.characterUid != clientContext.characterUid) or
       command.option == WithdrawOption::Kicked and command.characterUid == clientContext.characterUid)
  {
    protocol::AcCmdCRWithdrawGuildMemberCancel response{
      .status = protocol::GuildError::Unknown // ERROR_FAIL_UNKNOWN
    };
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  // If kick - use command.characterUid as target
  // If leave - use clientContext.characterUid as target
  const auto& characterUid = command.option == WithdrawOption::Kicked
    ? command.characterUid
    : clientContext.characterUid;

  // The guild is always the guild of the caller, a kick can only target a member of that guild.
  data::Uid guildUid{data::InvalidUid};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&guildUid](const data::Character& character)
    {
      guildUid = character.guildUid();
    });

  std::optional<protocol::GuildError> error{};
  const auto& guildRecord = GetServerInstance().GetDataDirector().GetGuild(guildUid);
  if (guildUid == data::InvalidUid || not guildRecord.IsAvailable())
  {
    error.emplace(protocol::GuildError::NoGuild);
  }
  else
  {
    guildRecord.Mutable([&characterUid, &error, option = command.option,
      callerUid = clientContext.characterUid](data::Guild& guild)
    {
      if (not std::ranges::contains(guild.members(), characterUid))
      {
        // The character to withdraw is not a member of the guild of the caller
        error.emplace(protocol::GuildError::NoUserOrOffline);
        spdlog::warn("Character {} tried to withdraw character {} who is not a member of guild {}",
          callerUid,
          characterUid,
          guild.uid());
        return;
      }

      if (option == WithdrawOption::Leave && guild.owner() == characterUid)
      {
        // The owner must transfer the ownership or disband the guild, a guild always has an owner
        error.emplace(protocol::GuildError::NoAuthority);
        spdlog::warn("Character {} tried to leave guild {} which they own",
          characterUid,
          guild.uid());
        return;
      }

      if (option == WithdrawOption::Kicked)
      {
        const bool isCallerOwner = guild.owner() == callerUid;
        const bool isCallerOfficer = std::ranges::contains(guild.officers(), callerUid);
        const bool isTargetPrivileged = guild.owner() == characterUid
          || std::ranges::contains(guild.officers(), characterUid);

        if (not isCallerOwner && not (isCallerOfficer && not isTargetPrivileged))
        {
          error.emplace(protocol::GuildError::NoAuthority);
          spdlog::warn("Character {} tried to kick character {} from guild {} without authority",
            callerUid,
            characterUid,
            guild.uid());
          return;
        }
      }

      if (option == WithdrawOption::Disband)
      {
        if (guild.owner() != characterUid)
        {
          // Command was to disband guild but caller is not the owner, report
          error.emplace(protocol::GuildError::NoAuthority);
          spdlog::warn("Character {} tried to disband guild {} but is not owner",
            characterUid,
            guild.uid());
          return;
        }

        const auto& guildMembers = guild.members();
        // Check that there is only 1 guild member and that member is the owner
        bool lastGuildMemberIsOwner = guildMembers.size() == 1 && guildMembers[0] == characterUid;
        if (not lastGuildMemberIsOwner || guild.officers().size() > 0)
        {
          error.emplace(protocol::GuildError::NotAlone);
          spdlog::warn("Character {} tried to disband guild {} with members and/or officers present",
            characterUid,
            guild.uid());
          return;
        }
      }
      
      if (std::ranges::find(guild.members(), characterUid) != guild.members().cend())
        guild.members().erase(std::ranges::find(guild.members(), characterUid));
      if (std::ranges::find(guild.officers(), characterUid) != guild.officers().cend())
        guild.officers().erase(std::ranges::find(guild.officers(), characterUid));
    });
  }

  if (error.has_value())
  {
    protocol::AcCmdCRWithdrawGuildMemberCancel cancel{
      .status = error.value()
    };
    _commandServer.QueueCommand<decltype(cancel)>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  // Reset character guild uid
  GetServerInstance().GetDataDirector().GetCharacter(characterUid).Mutable(
    [&guildUid](data::Character& character)
    {
      if (character.guildUid() == guildUid)
        character.guildUid() = data::InvalidUid;
    });

  // On disband the guild no longer has any members, so delete its record.
  if (command.option == WithdrawOption::Disband)
    GetServerInstance().GetDataDirector().GetGuildCache().Delete(guildUid);

  const protocol::AcCmdCRWithdrawGuildMemberOK response{
    .option = command.option};
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  const auto& authorityCharacterUid = clientContext.characterUid;
  for (const auto& [onlineClientId, onlineClientContext] : _clients)
  {
    // Notify online characters only
    if (not onlineClientContext.isAuthenticated)
      continue;

    // Leave option should not have a notify be sent to the leaver
    if (command.option == WithdrawOption::Leave and onlineClientContext.characterUid == characterUid)
      continue;

    // Check if this client is in the same guild as the withdrawn member
    // TODO: guild uid could be cached under client context for cheaper checks
    data::Uid onlineClientGuildUid{data::InvalidUid};
    GetServerInstance().GetDataDirector().GetCharacter(onlineClientContext.characterUid).Immutable(
      [&onlineClientGuildUid](const data::Character& character)
      {
        onlineClientGuildUid = character.guildUid();
      });

    if (onlineClientGuildUid != guildUid)
      continue;

    const protocol::AcCmdRCWithdrawGuildMemberNotify notify{
      .guildUid = guildUid,
      .guildMemberCharacterUid =
        command.option == WithdrawOption::Kicked ?
          authorityCharacterUid :
          onlineClientContext.characterUid,
      .withdrawnCharacterUid = characterUid,
      .option = command.option};

    _commandServer.QueueCommand<decltype(notify)>(
      onlineClientId,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::HandleUpdatePet(
  ClientId clientId,
  const protocol::AcCmdCRUpdatePet& command)
{
  protocol::AcCmdRCUpdatePet response{
    .petInfo = command.petInfo
  };

  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  response.petInfo.characterUid = clientContext.characterUid;

  // petId of 0 means deequip the active pet.
  if (command.petInfo.pet.petId == 0)
  {
    characterRecord.Mutable(
      [](data::Character& character)
      {
        character.petUid = data::InvalidUid;
      });
  }
  else
  {
    auto petUid = data::InvalidUid;
    bool hasUsedItem = false;

    characterRecord.Mutable(
      [this, &command, &petUid, &hasUsedItem](data::Character& character)
      {
        // The pets of the character.
        const auto storedPetRecords = GetServerInstance().GetDataDirector().GetPetCache().Get(
          character.pets());

        if (not storedPetRecords || storedPetRecords->empty())
        {
          return;
        }

        // Find the pet record based on the item used.
        for (const auto& petRecord : *storedPetRecords)
        {
          petRecord.Immutable(
            [&command, &petUid](const data::Pet& pet)
            {
              if (pet.itemUid() == command.petInfo.itemUid)
              {
                petUid = pet.uid();
              }
            });
        }

        if (command.itemUid)
        {
          hasUsedItem = GetServerInstance().GetItemSystem().HasItemInstance(
           character,
           *command.itemUid);
        }

        if (not hasUsedItem && petUid != data::InvalidUid)
        {
          character.petUid = petUid;
        }
      });

    if (petUid == data::InvalidUid)
    {
      throw std::runtime_error(std::format(
        "Character {} has no pet with petId {}",
        clientContext.characterUid,
        command.petInfo.pet.petId));
    }

    const auto petRecord = GetServerInstance().GetDataDirector().GetPet(petUid);
    petRecord.Immutable(
      [&response](const data::Pet& pet)
      {
        response.petInfo.pet.name = pet.name();
        response.petInfo.pet.birthDate = util::TimePointToAliciaTime(pet.birthDate());
      });

    if (hasUsedItem)
    {
      const auto isNameValid = locale::IsNameValid(command.petInfo.pet.name);
      const auto moderationVerdict = _serverInstance.GetModerationSystem().Moderate(
        command.petInfo.pet.name);

      if (not isNameValid || moderationVerdict.isPrevented)
      {
        SendUpdatePetCancel(clientId, protocol::AcCmdRCUpdatePetCancel{
          .petInfo = response.petInfo,
          .error = protocol::ChangeNicknameError::InvalidNickname});
        return;
      }

      // TODO: actually reduce the item count or remove it
      std::string currentName{};
      petRecord.Mutable(
        [&command, &currentName](data::Pet& pet)
        {
          currentName = pet.name();
          pet.name() = command.petInfo.pet.name;
        });

      response.petInfo.pet.name = command.petInfo.pet.name;

      // Log for moderation
      const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
        clientContext.characterUid).userName;
      spdlog::info("User '{}' changed the name of a pet ({}) from '{}' to '{}'",
        userName,
        petUid,
        currentName,
        command.petInfo.pet.name);
    }
  }

  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  for (const ClientId ranchClientId : ranchInstance.clients)
  {
    _commandServer.QueueCommand<decltype(response)>(ranchClientId, [response]()
      {
        return response;
      });
  }
}

void RanchDirector::SendUpdatePetCancel(
  ClientId clientId,
  const protocol::AcCmdRCUpdatePetCancel& command)
{
  _commandServer.QueueCommand<protocol::AcCmdRCUpdatePetCancel>(
    clientId,
    [command]()
    {
      return command;
    });
}

void RanchDirector::HandleUserPetInfos(
  ClientId clientId,
  const protocol::RanchCommandUserPetInfos& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::RanchCommandUserPetInfosOK response{};

  characterRecord.Mutable(
    [this, &command, &response](data::Character& character)
    {
      auto storedPetRecords = GetServerInstance().GetDataDirector().GetPetCache().Get(
        character.pets());
      if (!storedPetRecords || storedPetRecords->empty())
        return;

      protocol::BuildProtocolPets(response.pets,
        storedPetRecords.value());
    });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response](){
      return response;
    });
}

void RanchDirector::HandleIncubateEgg(
  ClientId clientId,
  const protocol::AcCmdCRIncubateEgg& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRIncubateEggOK response{
    response.incubatorSlot = command.incubatorSlot,
  };

  bool isIncubated = false;

  characterRecord.Mutable(
    [this, &clientContext, &command, &response, &isIncubated, clientId](data::Character& character)
    {
      const std::optional<registry::EggInfo> eggTemplate = _serverInstance.GetPetRegistry().GetEggInfo(
        command.itemTid);
      if (not eggTemplate)
      {
        //not tested
        protocol::AcCmdCRIncubateEggCancel cancel{
          cancel.cancel = 0,
          cancel.itemUid = command.itemUid,
          cancel.itemTid = command.itemUid,
          cancel.incubatorSlot = command.incubatorSlot};

        _commandServer.QueueCommand<decltype(cancel)>(
          clientId,
          [cancel]()
          {
            return cancel;
          });
        spdlog::warn("User tried to incubate something that is not an egg");
        return;
      }

      const auto eggRecord = GetServerInstance().GetDataDirector().CreateEgg();
      if (not eggRecord)
      {
        throw std::runtime_error(
          std::format("Failed to create egg for user {}", clientContext.userName));
      }

      eggRecord.Mutable([&command, &response, &character, &eggTemplate](data::Egg& egg)
        {
          
          egg.incubatorSlot = command.incubatorSlot;
          egg.incubatedAt = data::Clock::now();
          egg.boostsUsed = 0;
          egg.itemTid = command.itemTid;
          egg.itemUid = command.itemUid;

          character.eggs().emplace_back(egg.uid());

          // Fill the response with egg information.
          protocol::BuildProtocolEgg(response.egg, egg, eggTemplate.value().hatchDuration);
        });
      response.remainingIncubatorUses = ConsumeIncubatorUse(character);

      isIncubated = true;
    });

  if (not isIncubated)
    return;

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

   protocol::AcCmdCRIncubateEggNotify notify{
    .characterUid = clientContext.characterUid,
    .incubatorSlot = command.incubatorSlot,
    .egg = response.egg,
  };

  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  // Broadcast the egg incubation to all ranch clients.
  for (ClientId ranchClient : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClient == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClient,
      [notify]()
      {
        return notify;
      });
  }
}

void RanchDirector::HandleBoostIncubateEgg(
  ClientId clientId,
  const protocol::AcCmdCRBoostIncubateEgg& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRBoostIncubateEggOK response{
    .incubatorSlot = command.incubatorSlot};

  characterRecord.Mutable(
    [this, &command, &response](data::Character& character)
    {
      // find the Item record for Crystal
      const auto itemRecord = GetServerInstance().GetDataDirector().GetItemCache().Get(
        command.itemUid);
      if (not itemRecord)
        throw std::runtime_error("Item not found");
      
      // Populate response with item metadata
      itemRecord->Immutable([this, &response](const data::Item& item)
      {
        response.item = {
          .uid = item.uid(),
          .tid = item.tid()};
      });

      // Consume (1) item
      const auto& consumeVerdict = GetServerInstance().GetItemSystem().ConsumeItem(
        character,
        response.item.tid,
        1);

      // TODO: check if item is or can be consumed, response with `AcCmdCRBoostIncubateEggCancel`
      response.item.count = consumeVerdict.remainingItemCount;

      // Find the Egg record through the incubater slot.
      const auto eggRecord = GetServerInstance().GetDataDirector().GetEggCache().Get(
        character.eggs());
      if (not eggRecord)
        throw std::runtime_error("Egg not found");

      for (const auto& egg : *eggRecord)
      {
        egg.Mutable([this, &command, &response](data::Egg& eggData)
          {
            if (eggData.incubatorSlot() == command.incubatorSlot)
            {
              // retrieve egg template for the hatchDuration
              const registry::EggInfo eggTemplate = _serverInstance.GetPetRegistry().GetEggInfo(
                eggData.itemTid());

              eggData.boostsUsed() += 1;
              protocol::BuildProtocolEgg(response.egg, eggData, eggTemplate.hatchDuration);
            };
          });
      };
    });
    _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
};

void RanchDirector::HandleBoostIncubateInfoList(
  ClientId clientId,
  const protocol::AcCmdCRBoostIncubateInfoList&)
{
  protocol::AcCmdCRBoostIncubateInfoListOK response{
    .member1 = 0,
    .count = 0
  // for loop with a vector
  };
  
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestPetBirth(
  ClientId clientId,
  const protocol::AcCmdCRRequestPetBirth& command)
{
  // TODO: implement pity based on egg level provided by the client

  const auto& clientContext = GetClientContext(clientId);

  protocol::AcCmdCRRequestPetBirthOK response{
    .petBirthInfo = {
      .petInfo = {
        .characterUid = clientContext.characterUid,}
    },
  };

  bool petAlreadyExists = false;
  data::Tid petItemTid = data::InvalidTid;
  data::Uid petUid = data::InvalidUid;

  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);
  characterRecord.Mutable(
    [this, &clientContext, &command, &response, &petAlreadyExists, &petItemTid, &petUid](data::Character& character)
    {
      auto hatchingEggUid{data::InvalidUid};
      auto hatchingEggItemUid{data::InvalidUid};
      auto hatchingEggTid{data::InvalidTid};

      const auto eggRecord = GetServerInstance().GetDataDirector().GetEggCache().Get(
        character.eggs());
      if (not eggRecord)
        throw std::runtime_error("Egg records not available");

      // Find the egg that has hatched.
      for (const auto& egg : *eggRecord)
      {
        egg.Immutable(
          [&command, &response, &hatchingEggTid, &hatchingEggItemUid, &hatchingEggUid](
            const data::Egg& eggData)
          {
            if (eggData.incubatorSlot() == command.incubatorSlot)
            {
              hatchingEggUid = eggData.uid();
              hatchingEggTid = eggData.itemTid();
              hatchingEggItemUid = eggData.itemUid();

              response.petBirthInfo.petInfo.itemUid = hatchingEggItemUid;
            };
          });
      }

      // Remove the hatched egg from the incubator and from the character's inventory.
      if (auto it = std::ranges::find(character.eggs(), hatchingEggUid);
        it != character.eggs().end())
      {
        character.eggs().erase(it);
      }

      if (auto it = std::ranges::find(character.inventory(), hatchingEggItemUid);
        it != character.inventory().end())
      {
        character.inventory().erase(it);
      }

      //Delete the Item and Egg records
      GetServerInstance().GetDataDirector().GetEggCache().Delete(hatchingEggUid);
      GetServerInstance().GetDataDirector().GetItemCache().Delete(hatchingEggItemUid);

      const registry::EggInfo eggTemplate = _serverInstance.GetPetRegistry().GetEggInfo(
        hatchingEggTid);

      const auto petRecords = GetServerInstance().GetDataDirector().GetPetCache().Get(
        character.pets());

      // Collect the pet IDs the character already owns
      std::unordered_set<uint32_t> ownedPetIds;
      for (const auto& petRecord : *petRecords)
      {
        petRecord.Immutable([&ownedPetIds](const data::Pet& pet)
        {
          ownedPetIds.insert(pet.petId());
        });
      }

      // Roll a pet; if it is already owned, reroll up to (egg level - 1) times
      // (lv.1 eggs never reroll, lv.4 eggs reroll up to three times).
      const auto& hatchablePets = eggTemplate.hatchablePets;
      std::uniform_int_distribution<size_t> dist(0, hatchablePets.size() - 1);

      const uint32_t rerolls = eggTemplate.level - 1;
      uint32_t petId{};
      for (uint32_t roll = 0; roll <= rerolls; ++roll)
      {
        petItemTid = hatchablePets[dist(server::util::GetRandomEngine())];
        petId = _serverInstance.GetPetRegistry().GetPetInfo(petItemTid).petId;

        petAlreadyExists = ownedPetIds.contains(petId);
        if (not petAlreadyExists)
          break;
      }

      if (petAlreadyExists)
        return;

      // Create the pet
      const auto bornPet = GetServerInstance().GetDataDirector().CreatePet();
      if (not bornPet)
      {
        throw std::runtime_error(
          std::format("Failed to create pet for user {}", clientContext.userName));
      }

      bornPet.Mutable([&response, &petUid, petId](data::Pet& pet)
      {
        pet.name() = "";
        pet.petId() = petId;
        pet.birthDate() = data::Clock::now();
    
        // Fill the response with the born pet.
        response.petBirthInfo.petInfo.pet = {
          .petId = pet.petId(),
          .name = pet.name(),
          .birthDate = util::TimePointToAliciaTime(pet.birthDate())};
        petUid = pet.uid();
      });

      character.pets().emplace_back(petUid);
    });

  // Determine which item to create based on whether pet already exists
  constexpr data::Tid PityItemTid = 46018;
  const data::Tid itemTidToCreate = petAlreadyExists ? PityItemTid : petItemTid;

  auto createdItemUid = data::InvalidUid;
  characterRecord.Mutable([this, &createdItemUid, &itemTidToCreate](data::Character& character)
  {
    createdItemUid = GetServerInstance().GetItemSystem().AddItem(
      character, itemTidToCreate, 1);
  });

  if (createdItemUid != data::InvalidUid)
  {
    // If it's a pet item (not pity), link the newly created pet to the item
    if (!petAlreadyExists)
    {
      auto petRecord = GetServerInstance().GetDataDirector().GetPet(petUid);
      petRecord.Mutable([createdItemUid](data::Pet& pet)
      {
        pet.itemUid() = createdItemUid;
      });
    }

    // Fill response with the created item
    const auto itemRecord = GetServerInstance().GetDataDirector().GetItem(createdItemUid);
    itemRecord.Immutable([&response](const data::Item& item)
    {
      response.petBirthInfo.eggItem = {
        .uid = item.uid(),
        .tid = item.tid(),
        .count = item.count()};
    });
  }

  protocol::AcCmdCRRequestPetBirthNotify notify{
    .petBirthInfo = response.petBirthInfo
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
  
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  // Broadcast the egg hatching to all ranch clients.
  for (ClientId ranchClient : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClient == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClient,
      [notify]()
      {
        return notify;
      });
  }
};

void RanchDirector::HandlePetBornResult(
  ClientId clientId,
  const protocol::AcCmdCRPetBornResult& command)
{
  // This command is sent by the client after receiving the pet birth notification,
  // this signals the clients to remove the pet from the incubator

  protocol::AcCmdCRPetBornResultNotify response{
    .member1 = command.member1,
    .member2 = command.member2
  };

  // broadcast to all the ranch clients.
  const auto& clientContext = GetClientContext(clientId);
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  for (ClientId ranchClient : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClient == clientId)
      continue;
    
    _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
  }
  
}

void RanchDirector::BroadcastEquipmentUpdate(
  const ClientId clientId,
  const std::vector<data::Uid>& equippedItemUids,
  const std::vector<data::Uid>& unequippedItemUids)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRUpdateEquipmentNotify notify{
    .characterUid = clientContext.characterUid};

  const auto buildItems = [this](
    std::vector<protocol::Item>& protocolItems,
    const std::vector<data::Uid>& itemUids)
  {
    const auto itemRecords = GetServerInstance().GetDataDirector().GetItemCache().Get(itemUids);
    if (not itemRecords)
      return;

    protocol::BuildProtocolItems(protocolItems, *itemRecords);
    // The client crashes on items which it does not know.
    std::erase_if(protocolItems, [this](const protocol::Item& item)
    {
      return not GetServerInstance().GetItemRegistry().GetItem(item.tid).has_value();
    });
  };

  buildItems(notify.equippedItems, equippedItemUids);
  buildItems(notify.unequippedItems, unequippedItemUids);

  characterRecord.Immutable([this, &notify](const data::Character& character)
  {
    // Mount record
    const auto mountRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
      character.mountUid());

    mountRecord->Immutable([&notify](const data::Horse& mount)
    {
      protocol::BuildProtocolHorse(notify.mount, mount);
    });
  });

  // Broadcast to all the ranch clients.
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  for (ClientId ranchClientId : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

bool RanchDirector::HandleUseFoodItem(
  const data::Uid characterUid,
  const data::Uid mountUid,
  const data::Tid usedItemTid,
  protocol::AcCmdCRUseItemOK& response)
{
  // This action type has 
  response.type = protocol::AcCmdCRUseItemOK::ActionType::Feed;

  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    characterUid);
  const auto mountRecord = _serverInstance.GetDataDirector().GetHorse(
    mountUid);
  const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(
    usedItemTid);
  assert(itemTemplate && itemTemplate->foodParameters);

  bool canEat{false};
  bool isFavoredFood{false};

  // Update plenitude and friendliness points according to the item used and preference.
  mountRecord.Mutable([&itemTemplate, &canEat, &isFavoredFood](data::Horse& horse)
  {
    // The horse refuses food it is plenitude is full
    // The horse can still eat even if friendliness (intimacy) is maxed out
    if (horse.mountCondition.plenitude() >= HorseSystem::MaxPlenitude)
      return;

    isFavoredFood = HorseSystem::IsHorseFavoredFood(
      horse.uid(),
      static_cast<uint16_t>(horse.mountCondition.plenitude()),
      itemTemplate->foodParameters->preferenceType);

    canEat = HorseSystem::CanHorseEat(
      horse.uid(),
      static_cast<uint16_t>(horse.mountCondition.plenitude()),
      itemTemplate->foodParameters->preferenceType);

    // If the horse dislikes the food, it refuses to eat and
    // drops/ignores it, so we are done here
    if (not canEat)
      return;

    // Update horse plenitude
    horse.mountCondition.plenitude() = std::min(
      static_cast<uint16_t>(
        horse.mountCondition.plenitude() +
        itemTemplate->foodParameters->plenitudePoints),
      HorseSystem::MaxPlenitude);

    const uint32_t friendlinessPoints = isFavoredFood
      ? itemTemplate->foodParameters->friendlinessPoints
        + itemTemplate->foodParameters->friendlinessPoints / 2
      : itemTemplate->foodParameters->friendlinessPoints;

    // Update horse friendliness
    horse.mountCondition.friendliness() = std::min<uint32_t>(
      HorseSystem::MaxFriendliness,
      horse.mountCondition.friendliness() + friendlinessPoints);

    // TODO: confirm this behaviour
    // Rationale: friendliness/charm max = 1000, play activities unlock after ~111 and ~501
    // which roughly corresponds to attachment values
    horse.mountCondition.attachment() = std::min<uint32_t>(
      HorseSystem::MaxAttachment,
      horse.mountCondition.attachment() + friendlinessPoints);

    horse.mountCondition.boredom() = std::min<uint32_t>(
      HorseSystem::MaxBoredom,
      horse.mountCondition.boredom() + 1);
  });

  // `Bad` == 0 (false), indicates feed accept
  // `Good` == 1 (true), indicates feed reject
  response.playSuccessLevel =
    static_cast<protocol::AcCmdCRUseItemOK::PlaySuccessLevel>(canEat ? false : true);

  // todo: award experiences gained
  static constexpr uint8_t ExperiencePoints = 1;
  response.experiencePoints = canEat ? ExperiencePoints : 0;

  return true;
}

bool RanchDirector::HandleUseCleanItem(
  const data::Uid characterUid,
  const data::Uid mountUid,
  const data::Tid usedItemTid,
  protocol::AcCmdCRUseItemOK& response)
{
  response.type = protocol::AcCmdCRUseItemOK::ActionType::Wash;

  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    characterUid);
  const auto mountRecord = _serverInstance.GetDataDirector().GetHorse(
    mountUid);
  const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(
    usedItemTid);
  assert(itemTemplate && itemTemplate->careParameters);

  // Update clean and polish points according to the item used.
  mountRecord.Mutable([&itemTemplate](data::Horse& horse)
  {
    // NOTE: Base wash items have `polishPoints == 0`
    // In original gameplay, care skill 4 (Stylist, Lv 13+/Lv 24+) seems to control
    // the horse's shine and sparkle when repeatedly washed
    // Special wash items provide 1000 `polishPoints` directly
    // TODO: Add ranch skill bonus calculation for Stylist (SkillId = 4).

    switch (itemTemplate->careParameters->parts)
    {
      case registry::Item::CareParameters::Part::Body:
      {
        horse.mountCondition.bodyDirtiness() = 0;
        horse.mountCondition.bodyPolish() = std::min(
          static_cast<uint16_t>(
            horse.mountCondition.bodyPolish() +
            itemTemplate->careParameters->polishPoints),
          HorseSystem::MaxPolish);
        break;
      }
      case registry::Item::CareParameters::Part::Mane:
      {
        horse.mountCondition.maneDirtiness() = 0;
        horse.mountCondition.manePolish() = std::min(
          static_cast<uint16_t>(
            horse.mountCondition.manePolish() +
            itemTemplate->careParameters->polishPoints),
          HorseSystem::MaxPolish);
        break;
      }
      case registry::Item::CareParameters::Part::Tail:
      {
        horse.mountCondition.tailDirtiness() = 0;
        horse.mountCondition.tailPolish() = std::min(
          static_cast<uint16_t>(
            horse.mountCondition.tailPolish() +
            itemTemplate->careParameters->polishPoints),
          HorseSystem::MaxPolish);
        break;
      }
    }
    
    // Set horse charm (attractiveness) to new incremented value or max
    horse.mountCondition.charm() = std::min(
      static_cast<uint16_t>(
        horse.mountCondition.charm() + itemTemplate->careParameters->cleanPoints),
      HorseSystem::MaxCharm
    );

    // TODO: confirm this behaviour
    // Rationale: friendliness/charm max = 1000, play activities unlock after ~111 and ~501
    // which roughly corresponds to attachment values
    // Set horse attachment (boredom) value to new incremented value or max
    horse.mountCondition.attachment() = std::min(
      static_cast<uint16_t>(
        horse.mountCondition.attachment() + itemTemplate->careParameters->cleanPoints),
      HorseSystem::MaxAttachment
    );
  });

  // TODO: determine values
  response.experiencePoints = 1;
  // TODO: is this needed? confirm
  response.playSuccessLevel = protocol::AcCmdCRUseItemOK::PlaySuccessLevel::Perfect;

  // todo: client-side update of clean and polish stats

  return true;
}

bool RanchDirector::HandleUsePlayItem(
  const data::Uid characterUid,
  const data::Uid mountUid,
  const data::Tid usedItemTid,
  const protocol::AcCmdCRUseItem::PlaySuccessLevel successLevel,
  protocol::AcCmdCRUseItemOK& response)
{
  response.type = protocol::AcCmdCRUseItemOK::ActionType::Play;
  
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    characterUid);
  const auto mountRecord = _serverInstance.GetDataDirector().GetHorse(
    mountUid);
  const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(
    usedItemTid);
  assert(itemTemplate && itemTemplate->playParameters);

  // TODO: Make critical chance configurable. Currently 0->1 is 50% chance.
  std::uniform_int_distribution<uint32_t> critRandomDist(0, 1);
  auto crit = critRandomDist(server::util::GetRandomEngine());

  switch (successLevel)
  {
    case protocol::AcCmdCRUseItem::PlaySuccessLevel::Bad:
      response.playSuccessLevel = protocol::AcCmdCRUseItemOK::PlaySuccessLevel::Bad;
      break;
    case protocol::AcCmdCRUseItem::PlaySuccessLevel::Good:
      response.playSuccessLevel = crit ?
        protocol::AcCmdCRUseItemOK::PlaySuccessLevel::CriticalGood :
        protocol::AcCmdCRUseItemOK::PlaySuccessLevel::Good;
      break;
    case protocol::AcCmdCRUseItem::PlaySuccessLevel::Perfect:
      response.playSuccessLevel = crit ?
        protocol::AcCmdCRUseItemOK::PlaySuccessLevel::CriticalPerfect :
        protocol::AcCmdCRUseItemOK::PlaySuccessLevel::Perfect;
      break;
  }

  mountRecord.Mutable([&itemTemplate](data::Horse& horse)
  {
    // As dictated by the intimacy gauge in-game
    const auto& newFriendlinessValue = static_cast<uint16_t>(
      horse.mountCondition.friendliness() + itemTemplate->playParameters->friendlinessPoints);

    // TODO: do normal/crit good/perfect plays affect the increment value?
    // Set friendliness (intimacy) to incremented value or max
    horse.mountCondition.friendliness() = std::min(
      newFriendlinessValue,
      HorseSystem::MaxFriendliness);

    if (horse.mountCondition.boredom() >= HorseSystem::PlayBoredomDeduction)
      horse.mountCondition.boredom() -= HorseSystem::PlayBoredomDeduction;
    else
      horse.mountCondition.boredom() = 0;
  });

  // TODO: determine values
  response.experiencePoints = 1;

  return true;
}

bool RanchDirector::HandleUseCureItem(
  [[maybe_unused]] const data::Uid characterUid,
  [[maybe_unused]] const data::Uid mountUid,
  [[maybe_unused]] const data::Tid usedItemTid,
  protocol::AcCmdCRUseItemOK& response)
{
  response.type = protocol::AcCmdCRUseItemOK::ActionType::Cure;

  // TODO: Update the horse's stats based on the cure item used.

  response.experiencePoints = 1;

  return true;
}

void RanchDirector::HandleUseItem(
  ClientId clientId,
  const protocol::AcCmdCRUseItem& command)
{
  protocol::AcCmdCRUseItemOK response{
    response.itemUid = command.itemUid,
    response.remainingItemCount = command.always1,
    response.type = protocol::AcCmdCRUseItemOK::ActionType::Generic};

  auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  const auto usedItemUid = command.itemUid;
  const auto horseUid = command.horseUid;

  bool hasItem = false;
  bool hasHorse = false;
  uint32_t carrotCount = 0;
  std::string characterName;
  characterRecord.Immutable([&characterName, &usedItemUid, &horseUid, &hasItem, &hasHorse, &carrotCount](
    const data::Character& character)
  {
    hasItem = std::ranges::contains(character.inventory(), usedItemUid);;
    hasHorse = std::ranges::contains(character.horses(), horseUid)
      || character.mountUid() == horseUid;

    characterName = character.name();
    carrotCount = character.carrots();
  });

  if (not hasItem || not hasHorse)
    throw std::runtime_error("Item or horse not owned by the character");

  const auto mountRecord = GetServerInstance().GetDataDirector().GetHorse(
    command.horseUid);
  const auto itemRecord = GetServerInstance().GetDataDirector().GetItem(
    command.itemUid);

  auto usedItemTid = data::InvalidTid;
  itemRecord.Immutable([&usedItemTid](const data::Item& item)
  {
    usedItemTid = item.tid();
  });

  const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(
    usedItemTid);
  if (not itemTemplate)
    throw std::runtime_error("Item template not available");

  if (itemTemplate->type != registry::Item::Type::Consumable)
  {
    throw std::runtime_error(std::format(
      "Use of unconsumable item {} (tid: {})",
      command.itemUid,
      usedItemTid));
  }

  bool consumeItem = false;
  if (itemTemplate->foodParameters)
  {
    consumeItem = HandleUseFoodItem(
      clientContext.characterUid,
      horseUid,
      usedItemTid,
      response);
  }
  else if (itemTemplate->careParameters)
  {
    consumeItem = HandleUseCleanItem(
      clientContext.characterUid,
      horseUid,
      usedItemTid,
      response);
  }
  else if (itemTemplate->playParameters)
  {
    consumeItem = HandleUsePlayItem(
      clientContext.characterUid,
      horseUid,
      usedItemTid,
      command.playSuccessLevel,
      response);
  }
  else if (itemTemplate->cureParameters)
  {
    consumeItem = HandleUseCureItem(
      clientContext.characterUid,
      horseUid,
      usedItemTid,
      response);

    protocol::AcCmdCRMountInjuryHealOK cure{
      .horseUid = horseUid,
      .unk1 = 0,
      .unk2 = 0,
      .updatedCarrotCount = carrotCount
    };

    _commandServer.QueueCommand<decltype(cure)>(
      clientId,
      [cure]()
      {
        return cure;
      });
  }
  else if (usedItemTid == InstantGrowUpItemTid)
  {
    // Instantly matures a foal into an adult horse.
    protocol::AcCmdRCUpdateMountInfoNotify growUp{
      .characterUid = clientContext.characterUid,
      .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::PutHorseInRentOrBreedingSystem};

    mountRecord.Mutable([&growUp](data::Horse& horse)
    {
      if (horse.type() == data::Horse::Type::Foal)
        horse.type() = data::Horse::Type::Adult;

      protocol::BuildProtocolHorse(growUp.horse, horse);
    });

    clientContext.maturingFoals.erase(command.horseUid);

    _commandServer.QueueCommand<decltype(growUp)>(
      clientId,
      [growUp]()
      {
        return growUp;
      });

    protocol::AcCmdRCAddIdleMountInfoNotify addNotify{};
    addNotify.horse.horseOid =
      _ranches[clientContext.characterUid].tracker.GetHorseOid(command.horseUid);
    _ranches[clientContext.characterUid].herd.RespawnHorse(command.horseUid);
    mountRecord.Immutable([&addNotify](const data::Horse& horse)
    {
      protocol::BuildProtocolHorse(addNotify.horse.horse, horse);
    });

    if (clientContext.visitingRancherUid == clientContext.characterUid)
    {
      // The owner is on their own ranch; broadcast the new idle mount to everyone there.
      for (const ClientId& ranchClientId : _ranches[clientContext.characterUid].clients)
      {
        _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
          ranchClientId,
          [addNotify]()
          {
            return addNotify;
          });
      }
    }
    else
    {
      _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
        clientId,
        [addNotify]()
        {
          return addNotify;
        });

      protocol::AcCmdRCMobDead mobDead{
        .mobOid = addNotify.horse.horseOid};
      _commandServer.QueueCommand<protocol::AcCmdRCMobDead>(
        clientId,
        [mobDead]()
        {
          return mobDead;
        });
    }

    consumeItem = true;
  }
  else
  {
    spdlog::warn(
      "Use of unhandled item {} (tid: {})",
      command.itemUid,
      usedItemTid);
  }

  if (consumeItem)
  {
    characterRecord.Mutable([this, &usedItemTid, &response](data::Character& character)
    {
      const auto consumeVerdict = GetServerInstance().GetItemSystem().ConsumeItem(
        character, usedItemTid, 1);

      response.remainingItemCount = static_cast<uint16_t>(
        consumeVerdict.remainingItemCount);
    });
  }

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  // Perform a mount update
  constexpr uint32_t HorseRenameItemTid = 45003;
  const bool refreshMountInfo =
    usedItemTid == HorseRenameItemTid
    || response.type == protocol::AcCmdCRUseItemOK::ActionType::Feed
    || response.type == protocol::AcCmdCRUseItemOK::ActionType::Wash
    || response.type == protocol::AcCmdCRUseItemOK::ActionType::Play
    || response.type == protocol::AcCmdCRUseItemOK::ActionType::Cure;

  if (refreshMountInfo)
  {
    protocol::AcCmdCRUpdateMountInfoOK mountOk{
      .action = protocol::AcCmdCRUpdateMountInfo::Action::Rename,};

    const auto horseRecord = _serverInstance.GetDataDirector().GetHorse(horseUid);
    horseRecord.Immutable([&mountOk](const data::Horse& horse)
    {
      protocol::BuildProtocolHorse(mountOk.horse, horse);
    });

    _commandServer.QueueCommand<decltype(mountOk)>(
      clientId,
      [mountOk]()
      {
        return mountOk;
      });
  }
}

void RanchDirector::HandleHousingBuild(
  ClientId clientId,
  const protocol::AcCmdCRHousingBuild& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  const auto& housingRegistry = GetServerInstance().GetHousingRegistry();
  const auto* housingInfo = housingRegistry.GetHousing(command.housingTid);

  const auto rejectBuild = [this, clientId](const std::string_view reason)
  {
    spdlog::warn("Housing build rejected: {}", reason);

    // todo: the meaning of the status byte is not known, 1 is a generic failure
    constexpr protocol::AcCmdCRHousingBuildCancel cancel{.status = 1};
    _commandServer.QueueCommand<protocol::AcCmdCRHousingBuildCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
  };

  if (town::IsTown(clientContext.visitingRancherUid))
  {
    rejectBuild(std::format(
      "player {} tried to build in the town",
      clientContext.userName));
    return;
  }

  if (not housingInfo)
  {
    rejectBuild(std::format(
      "player {} requested unknown housing {}",
      clientContext.userName,
      command.housingTid));
    return;
  }

  bool meetsLevel = false;
  bool canAfford = true;
  const auto& itemSystem = GetServerInstance().GetItemSystem();

  characterRecord.Immutable(
    [&meetsLevel, &canAfford, &itemSystem, housingInfo](const data::Character& character)
    {
      meetsLevel = character.level() >= housingInfo->minLevel;

      for (const auto& resource : housingInfo->buildResources)
      {
        if (itemSystem.CountItem(character, resource.itemTid) < resource.quantity)
        {
          canAfford = false;
          return;
        }
      }
    });

  if (not meetsLevel)
  {
    rejectBuild(std::format(
      "User {} is below level {} required by housing {}",
      clientContext.userName,
      housingInfo->minLevel,
      housingInfo->id));
    return;
  }

  if (not canAfford)
  {
    rejectBuild(std::format(
      "User {} cannot afford housing {}",
      clientContext.userName,
      housingInfo->id));
    return;
  }

  const bool isIncubator = housingInfo->category == registry::IncubatorCategory;

  std::vector<data::Uid> replacedHousingUids;
  auto toppedUpHousingUid = data::InvalidUid;

  characterRecord.Immutable(
    [this, &replacedHousingUids, &toppedUpHousingUid, &housingRegistry, housingInfo, isIncubator](
      const data::Character& character)
    {
      const auto housingRecords = GetServerInstance().GetDataDirector().GetHousingCache().Get(
        character.housing());
      if (not housingRecords)
        return;

      for (const auto& housingRecord : *housingRecords)
      {
        housingRecord.Immutable(
          [&replacedHousingUids, &toppedUpHousingUid, &housingRegistry, housingInfo, isIncubator](
            const data::Housing& housing)
          {
            const auto* placedInfo = housingRegistry.GetHousing(housing.housingId());
            if (not placedInfo || placedInfo->category != housingInfo->category)
              return;

            if (isIncubator)
            {
              if (placedInfo->id == housingInfo->id)
                toppedUpHousingUid = housing.uid();
            }
            else
            {
              replacedHousingUids.emplace_back(housing.uid());
            }
          });
      }
    });

  protocol::AcCmdCRHousingBuildOK response{
    .member1 = clientContext.characterUid,
    .housingTid = command.housingTid,
    .member3 = 10,
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  auto housingUid = data::InvalidUid;

  if (toppedUpHousingUid != data::InvalidUid)
  {
    GetServerInstance().GetDataDirector().GetHousingCache().Get(toppedUpHousingUid)->Mutable(
      [housingInfo](data::Housing& housing)
      {
        const uint32_t toppedUp = housing.durability() + housingInfo->value2;
        housing.durability() = housingInfo->value3 > 0
          ? std::min(toppedUp, housingInfo->value3)
          : toppedUp;
      });
  }
  else
  {
    const auto housingRecord = GetServerInstance().GetDataDirector().CreateHousing();
    if (not housingRecord)
    {
      throw std::runtime_error(
        std::format("Failed to create housing for user {}", clientContext.userName));
    }

    housingRecord.Mutable([housingInfo, isIncubator, &housingUid](data::Housing& housing)
    {
      housing.housingId = housingInfo->id;
      housingUid = housing.uid();

      // Incubators never expire. They are spent by hatching instead, and a
      // `value2` of zero means this one is never spent at all.
      if (isIncubator)
        housing.durability = housingInfo->value2;
      else
        housing.expiresAt = std::chrono::system_clock::now() + std::chrono::days(20);
    });
  }

  characterRecord.Mutable(
    [&housingUid, &replacedHousingUids, &itemSystem, housingInfo](data::Character& character)
    {
      for (const auto& resource : housingInfo->buildResources)
      {
        std::ignore = itemSystem.ConsumeItem(
          character, resource.itemTid, resource.quantity);
      }

      for (const data::Uid replacedUid : replacedHousingUids)
      {
        const auto range = std::ranges::remove(character.housing(), replacedUid);
        character.housing().erase(range.begin(), range.end());
      }

      if (housingUid != data::InvalidUid)
        character.housing().emplace_back(housingUid);
    });

  for (const data::Uid replacedUid : replacedHousingUids)
    GetServerInstance().GetDataDirector().GetHousingCache().Delete(replacedUid);

  assert(clientContext.visitingRancherUid == clientContext.characterUid);

  protocol::AcCmdCRHousingBuildNotify notify{
    .member1 = 1,
    .housingId = command.housingTid,
  };

  // Broadcast to all the ranch clients.
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  for (ClientId ranchClientId : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
}

std::optional<uint32_t> RanchDirector::ConsumeIncubatorUse(data::Character& character)
{
  const auto& housingRegistry = GetServerInstance().GetHousingRegistry();

  const auto housingRecords = GetServerInstance().GetDataDirector().GetHousingCache().Get(
    character.housing());
  if (not housingRecords)
    return std::nullopt;

  auto spendableHousingUid = data::InvalidUid;
  auto permanentHousingUid = data::InvalidUid;

  for (const auto& housingRecord : *housingRecords)
  {
    housingRecord.Immutable(
      [&housingRegistry, &spendableHousingUid, &permanentHousingUid](const data::Housing& housing)
      {
        const auto* housingInfo = housingRegistry.GetHousing(housing.housingId());
        if (not housingInfo || housingInfo->category != registry::IncubatorCategory)
          return;

        if (housingInfo->value2 == 0)
          permanentHousingUid = housing.uid();
        else if (housing.durability() > 0)
          spendableHousingUid = housing.uid();
      });
  }

  // Nothing to spend, the ranch is hatching on the permanent incubator.
  if (spendableHousingUid == data::InvalidUid)
    return std::nullopt;

  const auto spendableRecord = GetServerInstance().GetDataDirector().GetHousingCache().Get(
    spendableHousingUid);
  if (not spendableRecord)
    return std::nullopt;

  std::optional<uint32_t> remainingUses;
  bool isExhausted = false;

  spendableRecord->Mutable(
    [&remainingUses, &isExhausted](data::Housing& housing)
    {
      housing.durability() = housing.durability() - 1;
      remainingUses = housing.durability();
      isExhausted = housing.durability() == 0;
    });

  if (isExhausted)
  {
    const auto range = std::ranges::remove(character.housing(), spendableHousingUid);
    character.housing().erase(range.begin(), range.end());

    GetServerInstance().GetDataDirector().GetHousingCache().Delete(spendableHousingUid);

    if (permanentHousingUid == data::InvalidUid)
    {
      spdlog::warn(
        "Character {} spent their incubator and has no permanent one to fall back on",
        character.uid());
    }
  }

  return remainingUses;
}

void RanchDirector::HandleHousingRepair(
  ClientId clientId,
  const protocol::AcCmdCRHousingRepair& command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  const auto rejectRepair = [this, clientId](const std::string_view reason)
  {
    spdlog::warn("Housing repair rejected: {}", reason);

    // todo: the meaning of the status byte is not known, 1 is a generic failure
    constexpr protocol::AcCmdCRHousingRepairCancel cancel{.status = 1};
    _commandServer.QueueCommand<protocol::AcCmdCRHousingRepairCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
  };

  if (town::IsTown(clientContext.visitingRancherUid))
  {
    rejectRepair(std::format(
      "player {} tried to repair in the town",
      clientContext.userName));
    return;
  }

  bool ownsHousing = false;
  characterRecord.Immutable(
    [&ownsHousing, &command](const data::Character& character)
    {
      ownsHousing = std::ranges::contains(character.housing(), command.housingUid);
    });

  if (not ownsHousing)
  {
    rejectRepair(std::format(
      "player {} does not own housing {}",
      clientContext.userName,
      command.housingUid));
    return;
  }

  uint16_t housingId = 0;
  const auto housingRecord = GetServerInstance().GetDataDirector().GetHousingCache(
    command.housingUid);

  housingRecord.Immutable([&housingId](const data::Housing& housing)
  {
    housingId = static_cast<uint16_t>(housing.housingId());
  });

  const auto* housingInfo = GetServerInstance().GetHousingRegistry().GetHousing(housingId);
  if (not housingInfo)
  {
    rejectRepair(std::format("housing {} has unknown housing id {}",
      command.housingUid, housingId));
    return;
  }

  if (housingInfo->repairResource.quantity == 0)
  {
    rejectRepair(std::format("housing {} is not repairable", housingInfo->id));
    return;
  }

  const auto& itemSystem = GetServerInstance().GetItemSystem();

  bool canAfford = false;
  characterRecord.Immutable(
    [&canAfford, &itemSystem, housingInfo](const data::Character& character)
    {
      canAfford = itemSystem.CountItem(character, housingInfo->repairResource.itemTid)
        >= housingInfo->repairResource.quantity;
    });

  if (not canAfford)
  {
    rejectRepair(std::format(
      "User {} cannot afford to repair housing {}",
      clientContext.userName,
      housingInfo->id));
    return;
  }

  characterRecord.Mutable(
    [&itemSystem, housingInfo](data::Character& character)
    {
      std::ignore = itemSystem.ConsumeItem(
        character,
        housingInfo->repairResource.itemTid,
        housingInfo->repairResource.quantity);
    });

  housingRecord.Mutable([](data::Housing& housing)
  {
    housing.expiresAt = std::chrono::system_clock::now() + std::chrono::days(20);
  });

  protocol::AcCmdCRHousingRepairOK response{
    .housingUid = command.housingUid,
    .member2 = 1,
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  assert(clientContext.visitingRancherUid == clientContext.characterUid);

  protocol::AcCmdCRHousingBuildNotify notify{
    .member1 = 1,
    .housingId = housingId,
  };

  // Broadcast to all the ranch clients.
  const auto& ranchInstance = _ranches[clientContext.visitingRancherUid];
  for (ClientId ranchClientId : ranchInstance.clients)
  {
    // Prevent broadcasting to self.
    if (ranchClientId == clientId)
      continue;

    _commandServer.QueueCommand<decltype(notify)>(
      ranchClientId,
      [notify]()
      {
        return notify;
      });
  }
};

void RanchDirector::HandleOpCmd(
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

void RanchDirector::HandleRequestLeagueTeamList(
  ClientId clientId,
  const protocol::RanchCommandRequestLeagueTeamList&)
{
  protocol::RanchCommandRequestLeagueTeamListOK response{
    .season = 46,
    .league = 0,
    .group = 1,
    .points = 4,
    .rank = 10,
    .previousRank = 200,
    .breakPoints = 0,
    .unk7 = 0,
    .unk8 = 0,
    .lastWeekLeague = 1,
    .lastWeekGroup = 100,
    .lastWeekRank = 4,
    .lastWeekAvailable = 1,
    .unk13 = 1,
    .members = {
      protocol::RanchCommandRequestLeagueTeamListOK::Member{
        .uid = 1,
        .points = 4000,
        .name = "test"
      }}
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRecoverMount(
  ClientId clientId,
  const protocol::AcCmdCRRecoverMount command)
{
  protocol::AcCmdCRRecoverMountOK response{
    .horseUid = command.horseUid};

  bool horseValid = false;
  const auto& characterUid = GetClientContext(clientId).characterUid;
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(characterUid);
  
  characterRecord.Mutable([this, &response, &horseValid](data::Character& character)
  {
    const bool ownsHorse = character.mountUid() == response.horseUid ||
      std::ranges::contains(character.horses(), response.horseUid);

    const auto horseRecord = GetServerInstance().GetDataDirector().GetHorse(
      response.horseUid);

    // Check if the character owns the horse or exists in the data director
    if (not ownsHorse || character.carrots() <= 0 || not horseRecord.IsAvailable())
    {
      spdlog::warn("Character {} unsuccessfully tried to recover horse {} stamina with {} carrots",
        character.name(), response.horseUid, character.carrots());
      return;
    }

    horseValid = true;
    horseRecord.Mutable([&character, &response](data::Horse& horse)
    {
      // Each stamina point costs one carrot.
      constexpr double StaminaPointPrice = 1.0;
      
      // The stamina points the horse needs to recover to reach maximum stamina.
      const int32_t recoverableStamina = HorseSystem::MaxStamina - horse.mountCondition.stamina();
      
      // Recover as much required stamina as the user can afford with
      // the threshold being the max recoverable stamina.
      const int32_t staminaToRecover = std::min(
        recoverableStamina,
        static_cast<int32_t>(std::floor(character.carrots() / StaminaPointPrice)));
      
      horse.mountCondition.stamina() += staminaToRecover;
      character.carrots() -= static_cast<int32_t>(
        std::floor(staminaToRecover * StaminaPointPrice));
  
      response.stamina = static_cast<uint16_t>(
        horse.mountCondition.stamina());
      response.updatedCarrots = character.carrots();
    });
  });

  if (not horseValid)
  {
    const protocol::AcCmdCRRecoverMountCancel cancelResponse{
      .horseUid = command.horseUid};

    _commandServer.QueueCommand<decltype(cancelResponse)>(
      clientId,
      [cancelResponse]()
      {
        return cancelResponse;
      });
    
    return;
  }
  
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

bool RanchDirector::HandleMountFamilyTree(
  const ClientId clientId,
  const protocol::AcCmdCRMountFamilyTree& command)
{
  using HierarchyPosition = protocol::AcCmdCRMountFamilyTreeOK::MountFamilyTreeItem::Position;

  auto& dataDirector = GetServerInstance().GetDataDirector();
  protocol::AcCmdCRMountFamilyTreeOK response{};

  const auto sendResponse = [this, clientId, &response]()
  {
    _commandServer.QueueCommand<decltype(response)>(clientId, [response]()
    {
      return response;
    });
  };

  const auto mountRecord = dataDirector.GetHorse(command.horseUid);
  if (not mountRecord)
  {
    sendResponse();
    return false;
  }

  // todo: cache this

  // Set if a needed ancestor record isn't loaded yet; the command is then
  // deferred and retried once the record becomes available.
  bool defer = false;

  // Reads a horse's parent UIDs (InvalidUid when unknown).
  const auto getParents = [&dataDirector, &defer](const data::Uid horseUid) -> data::Horse::Ancestors
  {
    if (horseUid == data::InvalidUid)
      return {};

    const auto record = dataDirector.GetHorse(horseUid);
    if (not record)
    {
      defer = true;
      return {};
    }

    data::Horse::Ancestors parents;
    record.Immutable([&parents](const data::Horse& horse) { parents = horse.ancestors; });
    return parents;
  };

  const auto addAncestor = [&dataDirector, &response, &defer](
    const data::Uid horseUid, const HierarchyPosition position)
  {
    if (horseUid == data::InvalidUid)
      return;

    const auto record = dataDirector.GetHorse(horseUid);
    if (not record)
    {
      defer = true;
      return;
    }

    record.Immutable([&response, position](const data::Horse& horse)
    {
      response.ancestors.emplace_back(protocol::AcCmdCRMountFamilyTreeOK::MountFamilyTreeItem{
        .hierarchyPosition = position,
        .name = horse.name(),
        .grade = static_cast<uint8_t>(horse.grade()),
        .skinTid = static_cast<uint16_t>(horse.parts.skinTid())});
    });
  };

  data::Horse::Ancestors parents;
  mountRecord.Immutable([&parents](const data::Horse& horse) { parents = horse.ancestors; });

  const auto paternal = getParents(parents.father);
  const auto maternal = getParents(parents.mother);

  addAncestor(parents.father, HierarchyPosition::Father);
  addAncestor(paternal.father, HierarchyPosition::PaternalGrandfather);
  addAncestor(paternal.mother, HierarchyPosition::PaternalGrandmother);
  addAncestor(parents.mother, HierarchyPosition::Mother);
  addAncestor(maternal.father, HierarchyPosition::MaternalGrandfather);
  addAncestor(maternal.mother, HierarchyPosition::MaternalGrandmother);

  if (defer)
    return true;

  sendResponse();
  return false;
}

void RanchDirector::HandleCheckStorageItem(
  ClientId clientId,
  const protocol::AcCmdCRCheckStorageItem command)
{
  // No need to respond, only indicate to the server that
  // a stored item has been viewed
  const auto& characterUid = GetClientContext(clientId).characterUid;
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(characterUid);

  bool characterHasStoredItem = false;
  characterRecord.Immutable([&characterHasStoredItem, command](const data::Character& character)
  {
    characterHasStoredItem = 
      std::ranges::contains(character.purchases(), command.storedItemUid) ||
      std::ranges::contains(character.gifts(), command.storedItemUid);
  });

  if (not characterHasStoredItem)
  {
    spdlog::warn("Character {} tried to check a stored item {} they do not have",
      characterUid, command.storedItemUid);
    return;
  }

  const auto& storedItemRecord = GetServerInstance().GetDataDirector().GetStorageItemCache(command.storedItemUid);
  storedItemRecord.Mutable([](data::StorageItem& storedItem)
  {
    storedItem.checked() = true;
  });
}

//! Changes the age of the calling character
//! If this is called, it implicitly means "hide age" is not selected on the client, so we show age
void RanchDirector::HandleChangeAge(
  const ClientId clientId,
  const protocol::AcCmdCRChangeAge command)
{
  const auto& clientContext = GetClientContext(clientId);

  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid)
    .Mutable([this, &clientContext, age = command.age](
      data::Character& character)
    {
      const auto settingsRecord = character.settingsUid() != data::InvalidUid
        ? GetServerInstance().GetDataDirector().GetSettings(character.settingsUid())
        : GetServerInstance().GetDataDirector().CreateSettings();

      if (not settingsRecord)
      {
        throw std::runtime_error(
          std::format("Failed to create or retrieve settings for user '{}'", clientContext.userName));
      }

      settingsRecord.Mutable(
        [&character, &age](data::Settings& settings)
        {
          // Age can only be changed if the "hide age and gender" option is not ticked
          settings.hideAge() = false;
          settings.age() = static_cast<uint8_t>(age);

          if (character.settingsUid() == data::InvalidUid)
            character.settingsUid = settings.uid();
        });
    });

  protocol::AcCmdCRChangeAgeOK response {
    .age = command.age};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  BroadcastChangeAgeNotify(
    clientContext.characterUid,
    clientContext.visitingRancherUid,
    command.age);
}

void RanchDirector::HandleHideAge(
  ClientId clientId,
  const protocol::AcCmdCRHideAge command)
{
  const auto& clientContext = GetClientContext(clientId);
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid)
    .Mutable([this, &clientContext, option = command.option](
      data::Character& character)
    {
      const auto settingsRecord = character.settingsUid() != data::InvalidUid
        ? GetServerInstance().GetDataDirector().GetSettings(character.settingsUid())
        : GetServerInstance().GetDataDirector().CreateSettings();

      if (not settingsRecord)
      {
        throw std::runtime_error(
          std::format("Failed to create or retrieve settings for user '{}'", clientContext.userName));
      }

      settingsRecord.Mutable(
        [&option, &character](data::Settings& settings)
        {
          settings.hideAge() = option == protocol::AcCmdCRHideAge::Option::Hidden;

          if (character.settingsUid() == data::InvalidUid)
            character.settingsUid = settings.uid();
        });
  });

  protocol::AcCmdCRHideAgeOK response {
    .option = command.option};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  BroadcastHideAgeNotify(
    clientContext.characterUid,
    clientContext.visitingRancherUid,
    command.option);
}

void RanchDirector::HandleStatusPointApply(
  ClientId clientId,
  const protocol::AcCmdCRStatusPointApply command)
{
  const auto& clientContext = GetClientContext(clientId);
  auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // Collect the owned horses by the user's character
  std::vector<data::Uid> ownedHorses;
  characterRecord.Mutable([&ownedHorses](data::Character& character)
  {
    ownedHorses.emplace_back(character.mountUid());
    std::ranges::copy(character.horses(), std::back_inserter(ownedHorses));
  });

  const bool isHorseOwned = std::ranges::contains(ownedHorses, command.horseUid);
  if (not isHorseOwned)
  {
    spdlog::warn(
      "Character {} tried to apply status points to unowned horse {}",
      clientContext.characterUid, command.horseUid);

    _commandServer.QueueCommand<protocol::AcCmdCRStatusPointApplyCancel>(
      clientId,
      []()
      {
        return protocol::AcCmdCRStatusPointApplyCancel{};
      });
    return;
  }

  const auto horseRecord = GetServerInstance().GetDataDirector().GetHorseCache().Get(
    command.horseUid);

  uint32_t horseGrade = 0;
  horseRecord->Immutable([&horseGrade](const data::Horse& horse)
  {
    horseGrade = horse.grade();
  });

  const auto* nextGradeInfo = GetServerInstance().GetHorseRegistry().GetGradeInfo(horseGrade + 1);

  bool applied = false;
  horseRecord->Mutable([&command, &applied, nextGradeInfo](data::Horse& horse)
  {
    if (horse.growthPoints() == 0)
      return;

    const int64_t agilityDelta = static_cast<int64_t>(command.stats.agility) - static_cast<int64_t>(horse.stats.agility());
    const int64_t ambitionDelta =  static_cast<int64_t>(command.stats.ambition) - static_cast<int64_t>(horse.stats.ambition());
    const int64_t rushDelta = static_cast<int64_t>(command.stats.rush) - static_cast<int64_t>(horse.stats.rush());
    const int64_t enduranceDelta = static_cast<int64_t>(command.stats.endurance) - static_cast<int64_t>(horse.stats.endurance());
    const int64_t courageDelta = static_cast<int64_t>(command.stats.courage) - static_cast<int64_t>(horse.stats.courage());

    // Decrease in any of the stats is not allowed.
    if (agilityDelta < 0
      || ambitionDelta < 0
      || rushDelta < 0
      || enduranceDelta < 0
      || courageDelta < 0)
    {
      return;
    }

   const auto totalPointsApplied = agilityDelta + ambitionDelta + rushDelta + enduranceDelta + courageDelta;

    // Increase  of  more than  one stat at a time is not allowed.
    if (totalPointsApplied > 1)
      return;

    const int32_t currentStatSum = horse.stats.agility() + horse.stats.ambition()
      + horse.stats.rush() + horse.stats.endurance() + horse.stats.courage();

    if (nextGradeInfo && currentStatSum >= nextGradeInfo->minStatSum)
      return;

    horse.stats.agility = command.stats.agility;
    horse.stats.ambition = command.stats.ambition;
    horse.stats.rush = command.stats.rush;
    horse.stats.endurance = command.stats.endurance;
    horse.stats.courage = command.stats.courage;
    horse.growthPoints() -= 1;

    if (nextGradeInfo && currentStatSum + 1 >= nextGradeInfo->minStatSum)
      horse.grade() += 1;

    applied = true;
  });

  if (not applied)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRStatusPointApplyCancel>(
      clientId,
      []()
      {
        return protocol::AcCmdCRStatusPointApplyCancel{};
      });
    return;
  }

  protocol::AcCmdCRStatusPointApplyOK response{};
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleGetGuildMemberList(
  ClientId clientId,
  const protocol::AcCmdCRGuildMemberList&)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid);

  // Get requesting character's guild
  auto guildUid = data::InvalidUid;
  characterRecord.Immutable([&guildUid](const data::Character& character)
  {
    guildUid = character.guildUid();
  });

  // Get and confirm guild exists
  const auto& guildRecord = GetServerInstance().GetDataDirector().GetGuild(guildUid);
  if (not guildRecord.IsAvailable())
  {
    protocol::AcCmdCRGuildMemberListCancel cancelResponse{
      .status = 2 // ERROR_FAIL_NOGUILD
    };

    _commandServer.QueueCommand<decltype(cancelResponse)>(
      clientId,
      [cancelResponse]()
      {
        return cancelResponse;
      });
    return;
  }

  // Build guild member list response
  protocol::AcCmdCRGuildMemberListOK response{};
  guildRecord.Immutable([this, &response](const data::Guild& guild)
  {
    for (const auto& member : guild.members())
    {
      const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(member);
      if (not characterRecord.IsAvailable())
      {
        spdlog::warn("Character {} is not available but is guild {} member", 
          member, guild.uid());
        continue;
      }

      characterRecord.Immutable([&guild, &response](const data::Character& character)
      {
        protocol::AcCmdCRGuildMemberListOK::MemberInfo memberInfo{
          .memberUid = character.uid(),
          .nickname = character.name(),
          .unk0 = 1,
          .unk2 = 3
        };

        if (guild.owner() == character.uid())
        {
          memberInfo.guildRole = protocol::GuildRole::Owner;
        }
        else if (std::ranges::contains(guild.officers(), character.uid()))
        {
          memberInfo.guildRole = protocol::GuildRole::Officer;
        }
        else
        {
          memberInfo.guildRole = protocol::GuildRole::Member;
        }

        response.members.emplace_back(memberInfo);
      });
    }
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestGuildMatchInfo(
  ClientId clientId,
  const protocol::AcCmdCRRequestGuildMatchInfo& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& guildRecord = GetServerInstance().GetDataDirector().GetGuild(command.guildUid);
  if (not guildRecord.IsAvailable())
  {
    spdlog::warn("Character {} tried to request guild match info for guild {} that does not exist",
      clientContext.characterUid, command.guildUid);

    protocol::AcCmdCRRequestGuildMatchInfoCancel cancelResponse{};
    _commandServer.QueueCommand<decltype(cancelResponse)>(
      clientId,
      [cancelResponse]()
      {
        return cancelResponse;
      });
    return;
  }

  protocol::AcCmdCRRequestGuildMatchInfoOK response{
    .unk2 = 2,
    .unk3 = 3,
    .unk4 = 4,
    .unk5 = 5,
    .unk8 = 8,
    .unk10 = 10
  };

  guildRecord.Immutable([&response](const data::Guild& guild)
  {
    response.guildUid = guild.uid();
    response.name = guild.name(); 
    response.rank = guild.rank();
    response.totalWins = guild.totalWins();
    response.totalLosses = guild.totalLosses();
    response.seasonalWins = guild.seasonalWins();
    response.seasonalLosses = guild.seasonalLosses();
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleUpdateGuildMemberGrade(
  ClientId clientId,
  const protocol::AcCmdCRUpdateGuildMemberGrade& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid);
  
  // Get requesting character's guild
  auto guildUid = data::InvalidUid;
  characterRecord.Immutable([&guildUid](const data::Character& character)
  {
    guildUid = character.guildUid();
  });

  protocol::AcCmdCRUpdateGuildMemberGradeCancel response{};
  if (guildUid == data::InvalidUid)
  {
    response.unk0 = 2; // ERROR_FAIL_NOGUILD
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  const auto& guildRecord = GetServerInstance().GetDataDirector().GetGuild(guildUid);
  if (not guildRecord.IsAvailable())
  {
    response.unk0 = 0; // ERROR_FAIL_SYSTEMERROR
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }

  bool fail = true;
  uint8_t status = 0;
  guildRecord.Mutable([&command, callingCharacterUid = clientContext.characterUid, &fail, &status](data::Guild& guild)
  {
    // Check if calling character is owner
    if (guild.owner() != callingCharacterUid)
    {
      status = 7; // ERROR_FAIL_NOAUTHORITY
      spdlog::warn("Character {}, who is not the owner of guild {}, tried to update member {} guild role to {}",
        callingCharacterUid, guild.uid(), command.characterUid, static_cast<uint8_t>(command.guildRole));
      return;
    }

    // Check if target character is in guild
    if (not std::ranges::contains(guild.members(), command.characterUid))
    {
      status = 1; // ERROR_FAIL_NOUSER
      spdlog::warn("Character {} tried to update character {} guild role to {} but they are not in guild {}",
        callingCharacterUid, command.characterUid, static_cast<uint8_t>(command.guildRole), guild.uid());
      return;
    }

    // TODO: make this configurable
    constexpr uint8_t MaxOfficers = 2;

    // If promoting, check if there is enough space for officers to promote
    if (command.guildRole == protocol::GuildRole::Officer && guild.officers().size() >= MaxOfficers)
    {
      // TODO: Write in guild chat that max officer count has been reached
      spdlog::warn("Character {} tried to update character {} guild role to officer but there are already max officers of {}",
        callingCharacterUid, command.characterUid, MaxOfficers);
      return;
    }

    // If promoting, check if target member is already an officer
    if (command.guildRole == protocol::GuildRole::Officer && std::ranges::contains(guild.officers(), command.characterUid))
    {
      // Tried to promote a guild member to officer but they are already an officer
      // TODO: Send a notify to the calling client of the target member's current guild role to update UI state 
      spdlog::warn("Character {} tried to update character {} guild role to officer but they are already an officer",
        command.characterUid, static_cast<uint8_t>(command.guildRole));
      return;
    }

    // If currently owner, set new owner and ensure not present in officers list
    // If currently officer, get erased from the officers list
    // If currently member, get placed in officers list
    switch (command.guildRole)
    {
      case protocol::GuildRole::Owner:
      {
        // Transfer of ownership - swap roles (owner becomes member)
        // Since owner is already a member, just overwrite owner with new owner
        guild.owner() = command.characterUid;
        // Ensure previous owner is not somehow in officers list
        const auto& index = std::ranges::find(guild.officers(), guild.owner());
        if (index != guild.officers().end())
          guild.officers().erase(index);
        // Fall through to handle removal of officer role from the target user.
        [[fallthrough]];
      }
      case protocol::GuildRole::Member:
      {
        // Demotion - Find and erase officer from list of officers
        // Ensure an officer being transferred ownership is removed from officers list
        const auto& index = std::ranges::find(guild.officers(), command.characterUid);
        if (index != guild.officers().end())
          guild.officers().erase(index);
        break;
      }
      case protocol::GuildRole::Officer:
      {
        // Promotion - Previously checked if there is enough space for a new officer
        guild.officers().emplace_back(command.characterUid);
        break;
      }
    }

    fail = false;
  });

  if (fail)
  {
    response.unk0 = status;
    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
    return;
  }
  
  // Broadcast to all online guild clients
  BroadcastUpdateGuildMemberGradeNotify(
    guildUid,
    command.characterUid,
    command.guildRole
  );

  // If ownership transfer
  if (command.guildRole == protocol::GuildRole::Owner)
  {
    // Broadcast ex-owner's new guild role as member
    BroadcastUpdateGuildMemberGradeNotify(
      guildUid,
      clientContext.characterUid,
      protocol::GuildRole::Member
    );
  }
}

void RanchDirector::HandleInviteToGuild(
  ClientId clientId,
  const protocol::AcCmdCRInviteGuildJoin& command)
{
  const auto& clientContext = GetClientContext(clientId);

  const auto inviterCharacterUid = clientContext.characterUid;
  auto inviterGuildUid = data::InvalidUid;
  _serverInstance.GetDataDirector().GetCharacter(inviterCharacterUid).Immutable(
    [&inviterGuildUid](const data::Character& character)
    {
      inviterGuildUid = character.guildUid();
    });

  auto inviteeCharacterUid = data::InvalidUid;
  auto inviteeGuildUid = data::InvalidUid;
  for (const auto& userInstance : _serverInstance.GetLobbyDirector().GetUsers() | std::views::values)
  {
    const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
      userInstance.characterUid);
    if (not characterRecord)
      continue;

    characterRecord.Immutable(
      [invitedCharacterName = command.characterName, &inviteeCharacterUid, &inviteeGuildUid](const data::Character& character)
      {
        if (character.name() != invitedCharacterName)
          return;
        inviteeCharacterUid = character.uid();
        inviteeGuildUid = character.guildUid();
      });

    if (inviteeCharacterUid != data::InvalidUid)
      break;
  }

  std::optional<protocol::GuildError> error;
  if (inviterGuildUid == data::InvalidUid)
  {
    // Inviter is not in a guild (should not be possible)
    error.emplace(protocol::GuildError::NoGuild);
    spdlog::warn(
      "Character {} tried to invite {} to guild but inviter is not in a guild",
      clientContext.characterUid,
      command.characterName);
  }
  else if (inviteeCharacterUid == data::InvalidUid)
  {
    // Invitee is not found or offline
    error.emplace(protocol::GuildError::NoUserOrOffline);
  }
  else if (inviteeCharacterUid == inviterCharacterUid)
  {
    // Player is trying to invite themselves to the guild
    error.emplace(protocol::GuildError::CannotInviteSelf);
  }
  else if (inviteeGuildUid != data::InvalidUid)
  {
    // Character is already in the guild or is already in another guild
    error.emplace(protocol::GuildError::JoinedGuild);
  }

  if (error.has_value())
  {
    protocol::AcCmdCRInviteGuildJoinCancel response{.error = error.value()};
    _commandServer.QueueCommand<decltype(response)>(clientId, [response]()
    {
      return response;
    });
    return;
  }

  // Character is found, is not in (a) guild and is online
  if (not GetServerInstance().GetLobbyDirector().InviteCharacterToGuild(
    inviteeCharacterUid,
    inviterGuildUid,
    clientContext.characterUid))
  {
    // The invitee became unavailable while the invitation was being prepared.
    const protocol::AcCmdCRInviteGuildJoinCancel response{
      .error = protocol::GuildError::NoUserOrOffline};
    _commandServer.QueueCommand<decltype(response)>(clientId, [response]()
    {
      return response;
    });
  }
}

void RanchDirector::HandleGetEmblemList(
  ClientId clientId,
  const protocol::AcCmdCREmblemList&)
{
  const auto& clientContext = GetClientContext(clientId);
  
  auto guildUid = data::InvalidUid;
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&guildUid](const data::Character& character)
    {
      guildUid = character.guildUid();
    });

  if (guildUid == data::InvalidUid)
  {
    protocol::AcCmdCREmblemListCancel cancel{};
    _commandServer.QueueCommand<decltype(cancel)>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  protocol::AcCmdCREmblemListOK response{};
  GetServerInstance().GetDataDirector().GetGuild(guildUid).Immutable(
    [](const data::Guild&)
    {
      // TODO: compile emblem list
    });
  
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
};

void RanchDirector::HandleChangeNickname(
  ClientId clientId,
  const protocol::AcCmdCRChangeNickname& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // Check if the new nickname is valid and passes moderation.
  const bool isNicknameValid = locale::IsNameValid(command.newNickname, 16);
  const auto moderationVerdict = _serverInstance.GetModerationSystem().Moderate(
    command.newNickname);

  if (not isNicknameValid or moderationVerdict.isPrevented)
  {
    SendChangeNicknameCancel(
      clientId,
      protocol::ChangeNicknameError::InvalidNickname);
    return;
  }

  // Check if the new nickname is unique.
  const bool isUnique = _serverInstance.GetDataDirector().GetDataSource().IsCharacterNameUnique(
    command.newNickname);
  if (not isUnique)
  {
    SendChangeNicknameCancel(
      clientId,
      protocol::ChangeNicknameError::DuplicateNickname);
    return;
  }

  bool hasItem = false;
  bool isNameClaimed = false;
  bool itemConsumed = false;
  uint32_t remainingItemCount = 0;
  std::string previousName{};

  characterRecord.Mutable(
    [this, &hasItem, &isNameClaimed, &itemConsumed, &remainingItemCount, &previousName, newName = command.newNickname](
      data::Character& character)
    {
      const data::Tid CharacterRenameItem = 46002;

      // todo: To reconsider, the client sends us UID of the item that was used
      //       to rename the character. This would allow us to not remember `CharacterRenameItem` and
      //       to use the item UID to find the item.

      // Check for the item first so that a name is not claimed without the item being consumed.
      hasItem = GetServerInstance().GetItemSystem().CountItem(character, CharacterRenameItem) > 0;
      if (not hasItem)
        return;

      // Claim the name, the uniqueness check above might have raced with another claim.
      isNameClaimed = GetServerInstance().GetDataDirector().GetDataSource().ClaimCharacterName(
        character.uid(), newName);
      if (not isNameClaimed)
        return;

      // The name is claimed in the data source, keep the record consistent with it.
      previousName = character.name();
      character.name() = newName;

      const auto consumeResult = GetServerInstance().GetItemSystem().ConsumeItem(
        character, CharacterRenameItem, 1);
      itemConsumed = consumeResult.itemConsumed;
      remainingItemCount = consumeResult.remainingItemCount;
    });

  if (not isNameClaimed and hasItem)
  {
    SendChangeNicknameCancel(
      clientId,
      protocol::ChangeNicknameError::DuplicateNickname);
    return;
  }

  if (not itemConsumed)
  {
    SendChangeNicknameCancel(
      clientId,
      protocol::ChangeNicknameError::NoOrIncorrectItem);
    return;
  }

  const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;
  spdlog::info("User '{}' changed their character's name from '{}' to '{}'",
    userName,
    previousName,
    command.newNickname);

  protocol::AcCmdCRChangeNicknameOK response{
    .itemUid = command.itemUid,
    .remainingItemCount = static_cast<uint16_t>(remainingItemCount),
    .newNickname = command.newNickname};

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::SendChangeNicknameCancel(
  const ClientId clientId,
  const protocol::ChangeNicknameError reason)
{
  _commandServer.QueueCommand<protocol::AcCmdCRChangeNicknameCancel>(
    clientId,
    [reason]()
    {
      return protocol::AcCmdCRChangeNicknameCancel{
        .error =  reason};
    });
}

void RanchDirector::HandleChangeSkillCardPreset(
  ClientId clientId,
  const protocol::AcCmdCRChangeSkillCardPreset command)
{
  const auto& clientContext = GetClientContext(clientId);
  if (command.skillSet.setId > 2)
  {
    // TODO: character tried to update skill set exceeding range, return?
    spdlog::warn("Character {} tried to update their skill set {} but character cannot have more than 2 skill sets",
      clientContext.characterUid, command.skillSet.setId);
    return;
  }
  else if (command.skillSet.skills.size() > 2)
  {
    spdlog::warn("Character {} tried to save more skills ({} skills) than a skill set can hold (2 skills)",
      clientContext.characterUid, command.skillSet.skills.size());
    return;
  }

  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid);
  characterRecord.Mutable(
    [&command](data::Character& character)
    {
      auto selectSkillSets = [&character](protocol::GameMode gamemode)
      { 
        switch (gamemode)
        {
          case protocol::GameMode::Magic:
            return &character.skills.magic();
          case protocol::GameMode::Speed:
            return &character.skills.speed();
          default:
            throw std::runtime_error("Gamemode is not recognised");
        }
      };

      const auto& skillSets = selectSkillSets(command.skillSet.gamemode);
      auto& skillSet = command.skillSet.setId == 0 ? skillSets->set1 : skillSets->set2;
      skillSet.slot1 = command.skillSet.skills[0];
      skillSet.slot2 = command.skillSet.skills[1];
    });
}

void RanchDirector::HandleUpdateDailyQuest(
  ClientId clientId,
  const protocol::AcCmdCRUpdateDailyQuest& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRUpdateDailyQuestOK response{};

  // Get or create the daily quest group for this character.
  data::Uid groupUid = data::InvalidUid;
  characterRecord.Immutable(
    [&groupUid](const data::Character& character)
    {
      groupUid = character.dailyQuestGroupUid();
    });

  const auto groupRecord = groupUid != data::InvalidUid
    ? _serverInstance.GetDataDirector().GetDailyQuestGroup(groupUid)
    : _serverInstance.GetDataDirector().CreateDailyQuestGroup();

  if (!groupRecord.IsAvailable())
  {
    spdlog::warn(
      "HandleUpdateDailyQuest: daily quest group unavailable for character {}",
      clientContext.characterUid);
  }
  else groupRecord.Mutable(
    [&command, &characterRecord, &response, groupUid](data::DailyQuestGroup& group)
    {
      // If this is a newly created group, link it back to the character.
      if (groupUid == data::InvalidUid)
      {
        const data::Uid newGroupUid = group.uid();
        characterRecord.Mutable(
          [newGroupUid](data::Character& character)
          {
            character.dailyQuestGroupUid() = newGroupUid;
          });
      }

      // Update quest progress.
      auto quests = group.quests();
      for (auto& entry : quests)
      {
        if (entry.questId == command.quest.questId)
        {
          entry.progress = command.quest.progress;
          break;
        }
      }
      group.quests = quests;

      // Only award carrots if they haven't been claimed yet for this group.
      if (!group.carrotsClaimed())
      {
        group.carrotsClaimed = true;
        characterRecord.Mutable(
          [&response](data::Character& character)
          {
            character.carrots() += 1000;
            response.newCarrotBalance = character.carrots();
          });
      }
      else
      {
        characterRecord.Immutable(
          [&response](const data::Character& character)
          {
            response.newCarrotBalance = character.carrots();
          });
      }
    });

  response.quest = {command.quest.questId, command.quest.progress, command.quest.rewardType, 1};
  response.unk_1 = 1;
  response.unk_2 = 1;

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRegisterDailyQuestGroup(
  ClientId clientId,
  const protocol::AcCmdCRRegisterDailyQuestGroup& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  data::Uid existingGroupUid = data::InvalidUid;
  characterRecord.Immutable(
    [&existingGroupUid](const data::Character& character)
    {
      existingGroupUid = character.dailyQuestGroupUid();
    });

  const auto& questRegistry = _serverInstance.GetQuestRegistry();

  // Fills a group's fields from the command and calculates total possible rewardPoints.
  const auto fillGroup = [&command, &questRegistry](data::DailyQuestGroup& group)
  {
    if (!command.dailyQuests.empty())
    {
      group.rewardId   = command.dailyQuests[0].rewardId;
      group.rewardType = command.dailyQuests[0].rewardType;
    }

    std::array<data::DailyQuestEntry, 3> quests{};
    for (size_t i = 0; i < 3 && i < command.dailyQuests.size(); ++i)
    {
      quests[i].questId  = command.dailyQuests[i].questId;
      quests[i].progress = command.dailyQuests[i].progress;
    }
    group.quests = quests;

    // Sum the rewardPoint of all 3 quest slots this determines the reward after completing the group of quests, 
    // not the individual quests themselves. Client sends this after completion too, safety net for us to ensure
    // that the client isnt cheating.
    uint32_t totalPoints = 0;
    for (const auto& entry : quests)
    {
      const auto questTemplate = questRegistry.GetQuest(entry.questId);
      if (questTemplate)
        totalPoints += questTemplate->rewardPoint;
    }
    group.rewardPoints = totalPoints;
  };

  if (existingGroupUid == data::InvalidUid)
  {
    const auto groupRecord = GetServerInstance().GetDataDirector().CreateDailyQuestGroup();
    groupRecord.Mutable(
      [&fillGroup, &characterRecord](data::DailyQuestGroup& group)
      {
        fillGroup(group);

        const data::Uid groupUid = group.uid();
        characterRecord.Mutable(
          [groupUid](data::Character& character)
          {
            character.dailyQuestGroupUid() = groupUid;
          });
      });
  }
  else
  {
    // If group exists, update all slots (there is no way to update individual slots)
    const auto groupRecord = _serverInstance.GetDataDirector().GetDailyQuestGroup(existingGroupUid);
    groupRecord.Mutable(
      [&fillGroup](data::DailyQuestGroup& group)
      {
        fillGroup(group);
      });
  }

  protocol::AcCmdCRRegisterDailyQuestGroupOK response{};
  response.status = 1;
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}
void RanchDirector::HandleConfirmItem(
  ClientId clientId,
  const protocol::AcCmdCRConfirmItem& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Get invoker's character name for logging
  std::string invokerCharacterName{};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&invokerCharacterName](const data::Character& character)
    {
      invokerCharacterName = character.name();
    });

  // Get current shop list
  const auto& shopList = GetServerInstance().GetLobbyDirector().GetShopManager().GetShopList();

  // Get recipient character uid, if it even exists
  // TODO: this checks against the data source if character by that name exists but does not load character
  // into memory
  const data::Uid recipientCharacterUid = GetServerInstance()
    .GetDataDirector()
    .GetDataSource()
    .RetrieveCharacterUidByName(command.recipientCharacterName);

  // Check if character is gifting self or current shop list contains the goods
  bool error{false};
  if (command.recipientCharacterName == invokerCharacterName)
  {
    // Invoker cannot gift to themselves
    spdlog::warn("Character '{}' ('{}') tried to confirm item (goods seq '{}') for themselves",
      clientContext.characterUid,
      invokerCharacterName,
      command.goodsSq);
    error = true;
  }
  else if (not shopList.goodsList.contains(command.goodsSq))
  {
    // Goods by that ID does not exist, return cancel
    spdlog::warn("Character '{}' tried to confirm item (goods seq '{}') for another character but goods was not found.",
      clientContext.characterUid,
      command.goodsSq);
    error = true;
  }
  else if (recipientCharacterUid == data::InvalidUid)
  {
    // Character by that name does not exist
    // No need to log this
    error = true;
  }

  if (error)
  {
    // An error has occurred, return with cancel
    protocol::AcCmdCRConfirmItemCancel cancel{};
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Recipient character exists, goods is valid.
  const auto& goods = shopList.goodsList.at(command.goodsSq);

  // Check if recipient has the item
  bool hasItem{true};
  GetServerInstance().GetDataDirector().GetCharacter(recipientCharacterUid).Immutable(
    [this, &hasItem, itemTid = goods.itemUid](const data::Character& character)
    {
      if (not GetServerInstance().GetItemSystem().HasItem(character, itemTid))
        hasItem = false;
    });

  protocol::AcCmdCRConfirmItemOK response{
    .recipientCharacterName = command.recipientCharacterName,
    .goodsSq = command.goodsSq,
    .canPurchase = hasItem};
  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });
}

void RanchDirector::HandleConfirmSetItem(
  ClientId clientId,
  const protocol::AcCmdCRConfirmSetItem& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Get current shop list
  const auto& shopList = GetServerInstance().GetLobbyDirector().GetShopManager().GetShopList();

  // Check if current shop list contains the goods
  if (not shopList.goodsList.contains(command.goodsSq))
  {
    // Goods by that ID does not exist, return error
    protocol::AcCmdCRConfirmSetItemCancel cancel{};
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Get goods from the goods list
  const auto& goods = shopList.goodsList.at(command.goodsSq);
  // Get item TID from the goods
  const auto& requestedTid = goods.itemUid;

  // Validate shop item and ensure server has it in the item registry
  const auto& itemRegistryRecord = GetServerInstance().GetItemRegistry().GetItem(requestedTid);

  // Return cancel response if some server error happens
  if (itemRegistryRecord.has_value())
  {
    // Check if character owns the item
    bool hasItem = false;
    GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
      [this, &requestedTid, &hasItem](const data::Character& character)
      {
        // For now `shopItemUid` is the item TID (ref: GoodsSQ)
        hasItem = GetServerInstance().GetItemSystem().HasItem(
          character,
          requestedTid);
      });

    // Parse `hasItem` as result and return response
    protocol::AcCmdCRConfirmSetItemOK response{
      .goodsSq = command.goodsSq,
      .result = static_cast<protocol::AcCmdCRConfirmSetItemOK::Result>(hasItem)
    };

    _commandServer.QueueCommand<decltype(response)>(
      clientId,
      [response]()
      {
        return response;
      });
  }
  else
  {
    // Some server error happened here
    protocol::AcCmdCRConfirmSetItemCancel cancel{};
    _commandServer.QueueCommand<decltype(cancel)>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
  }
}

void RanchDirector::HandleBuyOwnItem(
  ClientId clientId,
  const protocol::AcCmdCRBuyOwnItem& command)
{
  const auto& clientContext = GetClientContext(clientId);

  using OrderResult = protocol::AcCmdCRBuyOwnItemOK::OrderResult;
  using Purchase = protocol::AcCmdCRBuyOwnItemOK::Purchase;

  protocol::AcCmdCRBuyOwnItemOK response{};

  // Get current shop list
  const auto& shopList = GetServerInstance().GetLobbyDirector().GetShopManager().GetShopList();

  std::vector<data::Uid> newEquipmentUids{};
  std::vector<std::pair<data::Uid, protocol::Horse>> newHorseUids{};
  std::vector<std::pair<uint8_t, data::Uid>> expandMountSlotItems{};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [this, &shopList, &command, &response, &newEquipmentUids, &newHorseUids, &expandMountSlotItems](data::Character& character)
    {
      for (const auto& order : command.orders)
      {
        // Create an order result entry in the response
        auto& orderResult = response.orderResults.emplace_back(
          OrderResult{
            .order = order});

        // Check if a goods by that `GoodsSQ` exists in the shop
        if (not shopList.goodsList.contains(order.goodsSq))
        {
          // Goods list does not contains this goods, return unknown error and process next order
          orderResult.result = OrderResult::Result::UnknownError;
          continue;
        }

        // Get the shop goods
        const auto& goods = shopList.goodsList.at(order.goodsSq);

        // Get the item cost from the selected price range
        std::optional<int32_t> costOpt{};
        uint32_t priceRange{0};

        // If goods info, get price from selected price range, else from set price
        if (goods.setType == 0)
        {
          // To determine the price of set of goods iterate over the items
          // and match the order price ID to the price ID of one of the items.
          for (const auto& price : goods.items)
          {
            if (price.priceId == order.priceId)
            {
              costOpt.emplace(price.goodsPrice);
              priceRange = price.priceRange;
              break;
            }
          }

          if (not costOpt.has_value())
          {
            // Goods item with that price range not found, continue onto the next order
            orderResult.result = OrderResult::Result::NotAvailable;
            continue;
          }
        }
        else if (goods.setType == 1)
        {
          // TODO: incomplete implementation
          costOpt.emplace(goods.setPrice);
          priceRange = 1;
        }
        else
        {
          // Set type is unknown, return unknown error and move onto the next order
          orderResult.result = OrderResult::Result::UnknownError;
          continue;
        }

        // Get the item from the registry by item TID
        // `itemUid` in the goods entry is actually the item TID
        const auto& itemRegistryRecord = GetServerInstance().GetItemRegistry().GetItem(goods.itemUid);

        const bool isCashItem = goods.moneyType == ShopList::Goods::MoneyType::Cash;
        const int32_t cost = costOpt.value();

        const bool hasSufficientCarrots = character.carrots() >= cost;
        const bool canPurchaseCarrotItem = not isCashItem and hasSufficientCarrots;
        const bool hasSufficientCash = character.cash() >= cost;
        const bool canPurchaseCashItem = isCashItem and hasSufficientCash;

        const bool hasItem = GetServerInstance().GetItemSystem().HasItem(
          character, 
          itemRegistryRecord.value().tid);

        if (not canPurchaseCarrotItem and not canPurchaseCashItem)
        {
          // Insufficient carrot or cash balance
          orderResult.result = OrderResult::Result::OutOfMoney;
          continue;
        }
        // TODO: implement other checks defined in `ShopItemResult::Result`

        // Deduct from character carrot/cash balance
        if (isCashItem)
          character.cash() -= cost;
        else
          character.carrots() -= cost;

        // Horse purchase — create a horse record and add it to the stable
        if (itemRegistryRecord.value().mountPartSetInfo.has_value())
        {
          const auto& partSetInfo = itemRegistryRecord.value().mountPartSetInfo.value();
          const auto& horseRecord = GetServerInstance().GetDataDirector().CreateHorse();
          if (not horseRecord)
          {
            // Refund and report error
            if (isCashItem)
              character.cash() += cost;
            else
              character.carrots() += cost;
            orderResult.result = OrderResult::Result::UnknownError;
            continue;
          }

          data::Uid horseUid{data::InvalidUid};
          const auto* mountAbility = itemRegistryRecord.value().mountAbility.has_value()
                                       ? &itemRegistryRecord.value().mountAbility.value()
                                       : nullptr;

          horseRecord.Mutable(
            [&horseUid, tid = itemRegistryRecord.value().tid, &partSetInfo, mountAbility](data::Horse& horse)
            {
              const auto now = data::Clock::now();

              horse.tid() = tid;
              horse.dateOfBirth() = now;
              horse.mountCondition.stamina = 4000;
              horse.mountCondition.boredom = HorseSystem::MaxBoredom;
              horse.mountCondition.lastDailyCareTick = now;
              horse.growthPoints() = 0;
              horse.clazz = 1;
              horse.tendency() = 1;
              horse.luckState = 4;
              if (mountAbility)
              {
                horse.grade() = mountAbility->grade;
                horse.stats.agility() = mountAbility->agility;
                horse.stats.ambition() = mountAbility->ambition;
                horse.stats.courage() = mountAbility->courage;
                horse.stats.endurance() = mountAbility->endurance;
                horse.stats.rush() = mountAbility->rush;
              }
              horse.parts.skinTid() = partSetInfo.skinId;
              horse.parts.faceTid() = partSetInfo.faceId;
              horse.parts.maneTid() = partSetInfo.maneId;
              horse.parts.tailTid() = partSetInfo.tailId;
              horse.appearance.scale() = partSetInfo.scale;
              horse.appearance.legLength() = partSetInfo.legLength;
              horse.appearance.legVolume() = partSetInfo.legVolume;
              horse.appearance.bodyLength() = partSetInfo.bodyLength;
              horse.appearance.bodyVolume() = partSetInfo.bodyVolume;
              horse.emblemUid() = partSetInfo.emblemId;
              horseUid = horse.uid();
            });

          character.horses().emplace_back(horseUid);

          // Add to the buy response so the client registers the horse purchase
          // (triggers horse naming dialog and stable update)
          auto& purchase = response.purchases.emplace_back(
            Purchase{.equipImmediately = false});
          purchase.item.uid = static_cast<uint32_t>(horseUid);
          purchase.item.tid = static_cast<uint32_t>(itemRegistryRecord.value().tid);
          purchase.item.count = 1;

          protocol::Horse protocolHorse{};
          horseRecord.Immutable([&protocolHorse](const data::Horse& horse)
            {
              protocol::BuildProtocolHorse(protocolHorse, horse);
            });
          newHorseUids.emplace_back(horseUid, protocolHorse);
          continue;
        }

        // Add item directly to character's inventory
        data::Uid itemUid{data::InvalidUid};
        if (itemRegistryRecord.value().type == registry::Item::Type::Temporary)
        {
          itemUid = GetServerInstance().GetItemSystem().AddItem(
            character,
            itemRegistryRecord.value().tid,
            std::chrono::hours(priceRange));
        }
        else
        {
          itemUid = GetServerInstance().GetItemSystem().AddItem(
            character,
            itemRegistryRecord.value().tid,
            priceRange);
        }

        // Append the purchase result into the response
        GetServerInstance().GetDataDirector().GetItem(itemUid).Immutable(
          [&order, &response](const data::Item& item)
          {
            auto& purchase = response.purchases.emplace_back(
              Purchase{
                .equipImmediately = order.equipImmediately});
            protocol::BuildProtocolItem(purchase.item, item);
          });

        if (itemRegistryRecord.value().prerequisiteLevel.has_value())
        {
          // This item is a horse slot expansion item, store it to send to the client
          // and instantly unlock the slots (bypasses AcCmdCRGetItemFromStorageOK handler logic)
          expandMountSlotItems.emplace_back(
            itemRegistryRecord.value().prerequisiteLevel.value(),
            itemUid);
        }

        // Queue for equipping only if the player requested it and doesn't own it yet
        if (order.equipImmediately && not hasItem)
          newEquipmentUids.emplace_back(itemUid);
      }

      // Update character's balance
      response.newCarrots = character.carrots();
      response.newCash = character.cash();
    });

  // All checks are completed and transaction can go ahead
  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });

  // Sort horse slot expansion items by prerequisite level to,
  // send it in the correct oder
  std::sort(
    expandMountSlotItems.begin(),
    expandMountSlotItems.end(),
    [](const auto& a, const auto& b)
    {
      return a.first < b.first;
    });

  // Handle horse slot expansion items
  for (const data::Uid itemUid : expandMountSlotItems | std::views::values)
  {
    HandleExpandMountSlot(clientId, protocol::AcCmdCRExpandMountSlot{
      .itemUid = itemUid});
  }

  // Register purchased horses with the ranch tracker and notify the client
  for (auto& [horseUid, protocolHorse] : newHorseUids)
  {
    AddRanchHorse(clientContext.characterUid, horseUid);

    protocol::AcCmdRCAddIdleMountInfoNotify notify{};
    notify.horse.horseOid = _ranches[clientContext.characterUid].tracker.GetHorseOid(horseUid);
    notify.horse.horse = std::move(protocolHorse);

    _commandServer.QueueCommand<protocol::AcCmdRCAddIdleMountInfoNotify>(
      clientId, [notify]()
      {
        return notify;
      });
  }

  // Process all the equipment marked for equipping
  for (const auto& equipmentUid : newEquipmentUids)
  {
    HandleWearEquipment(
      clientId,
      protocol::AcCmdCRWearEquipment{
        .equipmentUid = equipmentUid
      });
  }
}

void RanchDirector::HandleSendGift(
  ClientId clientId,
  const protocol::AcCmdCRSendGift& command)
{
  const auto& clientContext = GetClientContext(clientId);

  std::string invokerCharacterName{};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Immutable(
    [&invokerCharacterName](const data::Character& character)
    {
      invokerCharacterName = character.name();
    });

  // Moderate the gift message before processing the transaction.
  if (_serverInstance.GetModerationSystem().Moderate(command.message).isPrevented)
  {
    spdlog::warn("Character '{}' ('{}') tried to send a gift with a blocked message: '{}'",
      clientContext.characterUid,
      invokerCharacterName,
      command.message);

    const protocol::AcCmdCRSendGiftCancel cancel{};
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Get current shop list
  const auto& shopList = GetServerInstance().GetLobbyDirector().GetShopManager().GetShopList();

  // Get recipient character uid, if it even exists
  // TODO: this checks against the data source if character by that name exists but does not load character
  //       into the memory
  const data::Uid recipientCharacterUid = GetServerInstance()
    .GetDataDirector()
    .GetDataSource()
    .RetrieveCharacterUidByName(command.recipientCharacterName);

  bool error{false};
  // Check if gifting self or current shop list contains the goods
  if (command.recipientCharacterName == invokerCharacterName)
  {
    // Invoker cannot gift themself
    spdlog::warn("Character '{}' ('{}') tried to send gift (goods seq '{}') to themself.",
      clientContext.characterUid,
      invokerCharacterName,
      command.order.goodsSq);
    error = true;
  }
  else if (not shopList.goodsList.contains(command.order.goodsSq))
  {
    // Goods by that ID does not exist, return cancel
    spdlog::warn("Character '{}' tried to send gift (goods seq '{}') to another character but goods was not found.",
      clientContext.characterUid,
      command.order.goodsSq);
    error = true;
  }
  else if (recipientCharacterUid == data::InvalidUid)
  {
    // Character by that name does not exist
    // No need to log this
    error = true;
  }

  protocol::AcCmdCRSendGiftCancel cancel{};
  if (error)
  {
    // An error has occurred, return with cancel
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Recipient character exists, goods is valid.
  const auto& goods = shopList.goodsList.at(command.order.goodsSq);

  // Get item information
  const auto& itemRegistryRecord = GetServerInstance().GetItemRegistry().GetItem(goods.itemUid);
  if (not itemRegistryRecord.has_value())
  {
    // Item does not exist in registry
    spdlog::warn("Character '{}' tried to gift shop item (goods sq '{}') with invalid item tid '{}'.",
      clientContext.characterUid,
      command.order.goodsSq,
      goods.itemUid);
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Check if recipient has the item
  bool hasItem{true};
  GetServerInstance().GetDataDirector().GetCharacter(recipientCharacterUid).Immutable(
    [this, &hasItem, itemTid = goods.itemUid](const data::Character& character)
    {
      hasItem = GetServerInstance().GetItemSystem().HasItem(character, itemTid);
    });

  if (hasItem)
  {
    // TODO: prepare for the possibility that invoker is gifting an item that can stack
    // Like items with duration or consumables
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Recipient character exists, goods is valid and recipient does not have the item,
  // process the transaction.
  protocol::AcCmdCRSendGiftOK response{
    .giftOrderResult = protocol::AcCmdCRSendGiftOK::GiftOrderResult{
      .order = command.order
    }};

  // If set type is goods info, get price from selected price range, else from set price
  std::optional<uint32_t> cost{};
  uint32_t priceRange{0};
  if (goods.setType == 0)
  {
    // Loop through each price range
    for (const auto& price : goods.items)
    {
      // Check if price ID for the goods matches that of the one selected by the character
      if (price.priceId == command.order.priceId)
      {
        // Price found by price ID, store cost and price range
        cost.emplace(price.goodsPrice);
        priceRange = price.priceRange;
        break;
      }
    }

    if (not cost.has_value())
    {
      // Goods with that price range not found
      spdlog::warn("Character '{}' tried to gift shop item (goods sq '{}') with invalid price id '{}'.",
        clientContext.characterUid,
        command.order.goodsSq,
        command.order.priceId);
      response.giftOrderResult.error = true;
    }
  }
  else if (goods.setType == 1)
  {
    // TODO: incomplete implementation
    cost.emplace(goods.setPrice);
    priceRange = 1;
  }
  else
  {
    // Set type is unknown, return unknown error and move onto the next order
    response.giftOrderResult.error = true;
  }

  // Deduct from invoking character's balance (carrots or cash)
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [&response, moneyType = goods.moneyType, &cost](data::Character& character)
    {
      // Deduct from balance depending on goods money type
      if (moneyType == ShopList::Goods::MoneyType::Cash)
        character.cash() -= cost.value();
      else
        character.carrots() -= cost.value();

      // Set balance values in response
      response.carrots = character.carrots();
      response.cash = character.cash();
    });

  // Add item to system
  GetServerInstance().GetDataDirector().GetCharacter(recipientCharacterUid).Mutable(
    [this, &goods, &priceRange, &command, &invokerCharacterName, registryItem = itemRegistryRecord.value()]
      (data::Character& character)
    {
      data::Uid itemUid{data::InvalidUid};

      // If expirable item, add with duration, else with count
      if (registryItem.type == registry::Item::Type::Temporary)
      {
        itemUid = GetServerInstance().GetItemSystem().AddItem(
          character,
          registryItem.tid,
          std::chrono::hours(priceRange));
      }
      else
      {
        itemUid = GetServerInstance().GetItemSystem().AddItem(
          character,
          registryItem.tid,
          priceRange);
      }

      // Create storage item and populate with gift details
      data::Uid storageItemUid{data::InvalidUid};
      GetServerInstance().GetDataDirector().CreateStorageItem().Mutable(
        [this, &storageItemUid, &itemUid, &command, &goods, &registryItem, &invokerCharacterName]
          (data::StorageItem& storageItem)
        {
          storageItemUid = storageItem.uid();
          storageItem.goodsSq() = command.order.goodsSq;
          storageItem.priceId() = command.order.priceId;
          storageItem.carrots() = goods.bonusGameMoney;
          storageItem.duration() = std::chrono::days(7); // TODO: configurable?
          storageItem.createdAt() = util::Clock::now();
          storageItem.sender() = invokerCharacterName;
          storageItem.message() = command.message;

          GetServerInstance().GetDataDirector().GetItem(itemUid).Immutable(
            [&storageItem](const data::Item& item)
            {
              storageItem.items() = {
                data::StorageItem::Item{
                  .tid = item.tid(),
                  .count = item.count(),
                  .duration = item.duration()}};
            });
        });

      // Add storage item to recipient's gift storage
      character.gifts().emplace_back(storageItemUid);
    });

  // Gifting is successful, indicate and return response
  response.giftOrderResult.error = false;
  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });

  // Notify recipient of new item in gift box (if they are online)
  GetServerInstance().GetRanchDirector().SendStorageNotification(
    recipientCharacterUid,
    protocol::AcCmdCRRequestStorage::Category::Gifts);
}

void RanchDirector::HandlePasswordAuth(
  ClientId clientId,
  const protocol::AcCmdCRPasswordAuth)
{
  protocol::AcCmdCRPasswordAuthOK response {
    .action = protocol::AcCmdCRPasswordAuthOK::Action::Authenticated
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestDailyQuestReward(
  ClientId clientId,
  const protocol::AcCmdCRRequestDailyQuestReward& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRRequestDailyQuestRewardOK response{};

  // Get character's daily quest group
  data::Uid groupUid = data::InvalidUid;
  characterRecord.Immutable([&groupUid](const data::Character& character)
  {
    groupUid = character.dailyQuestGroupUid();
  });

  if (groupUid == data::InvalidUid)
  {
    return;
  }

  const auto groupRecord = _serverInstance.GetDataDirector().GetDailyQuestGroup(groupUid);
  if (!groupRecord.IsAvailable())
  {
    return;
  }

  // Check if the command rewardPoints match the accumulated points in the group
  bool pointsMatch = false;
  groupRecord.Immutable([&pointsMatch, commandPoints = command.rewardPoints](const data::DailyQuestGroup& group)
  {
    pointsMatch = (group.rewardPoints() >= commandPoints);
  });

  if (!pointsMatch)
  {
    spdlog::warn("HandleRequestDailyQuestReward: Character {} reward points do not match", clientContext.characterUid);
    return;
  }

  // Get the quest registry and find the appropriate reward
  const auto& questRegistry = _serverInstance.GetQuestRegistry();

  // Find the highest reward tier that doesn't exceed the command rewardPoints
  std::optional<registry::QuestRewardPoint> bestReward;
  uint32_t bestRewardPoints = 0;

  for (const auto& [points, rewardPoint] : questRegistry.GetQuestRewardPoints())
  {
    // Only consider rewards that don't exceed the requested points
    if (points <= command.rewardPoints && points > bestRewardPoints)
    {
      bestReward = rewardPoint;
      bestRewardPoints = points;
    }
  }

  if (!bestReward.has_value())
  {
    return;
  }

  const auto& rewardPoint = bestReward.value();

  // Award the items to the character
  characterRecord.Mutable([this, &response, &rewardPoint](data::Character& character)
    {
      for (const auto& rewardItem : rewardPoint.items)
      {
        const data::Uid itemUid = _serverInstance.GetItemSystem().AddItem(
          character, rewardItem.tid, rewardItem.count);

        const auto itemRecord = _serverInstance.GetDataDirector().GetItem(itemUid);

        itemRecord.Immutable(
          [&response](const data::Item& item)
          {
            auto& protocolItem = response.rewards.items.emplace_back();
            protocol::BuildProtocolItem(protocolItem, item);
          });
      }
    });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });

  protocol::AcCmdCRUpdateDailyQuestOK response2{};

  characterRecord.Mutable([&response2](data::Character& character)
    {
      response2.newCarrotBalance = character.carrots();
    });
  response2.quest = {command.questTid, 0, 0, 1};
  response2.unk_1 = 1;
  response2.unk_2 = 1;

  _commandServer.QueueCommand<decltype(response2)>(
    clientId,
    [response2]()
    {
      return response2;
    });
}

void RanchDirector::HandleUpdateMountInfo(
  ClientId clientId,
  const protocol::AcCmdCRUpdateMountInfo command)
{
  const auto& clientContext = GetClientContext(clientId);

  if (command.action == protocol::AcCmdCRUpdateMountInfo::Action::ReturnToNature)
  {
    ReturnHorseToNature(
      clientContext.characterUid,
      command.horse.uid,
      clientContext.userName,
      false);
  }

  const protocol::AcCmdCRUpdateMountInfoOK response{
    .action = command.action,
    .horse = command.horse};
  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRegisterQuest(
  ClientId clientId,
  const protocol::AcCmdCRRegisterQuest& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // Check if the character already has this quest active.
  bool alreadyHasQuest = false;
  characterRecord.Immutable([this, &alreadyHasQuest, questId = command.questId](const data::Character& character)
  {
    const auto questRecords = _serverInstance.GetDataDirector().GetQuestCache().Get(character.quests());
    if (not questRecords)
      return;
    for (const auto& questRecord : *questRecords)
    {
      questRecord.Immutable([&alreadyHasQuest, questId](const data::Quest& quest)
      {
        if (quest.questId() == questId
          && quest.isCompleted() != data::Quest::Status::Completed)
          alreadyHasQuest = true;
      });
    }
  });

  if (alreadyHasQuest)
  {
    spdlog::warn("HandleRegisterQuest: Character {} already has quest {} active",
      clientContext.characterUid, command.questId);
    return;
  }

  // Create a new quest record, populate it, and attach it to the character.
  const auto questRecord = _serverInstance.GetDataDirector().CreateQuest();
  questRecord.Mutable([questId = command.questId](data::Quest& quest)
  {
    quest.questId() = questId;
    quest.isCompleted() = data::Quest::Status::InProgress;
    quest.progress() = 0;
  });

  data::Uid newQuestUid = data::InvalidUid;
  questRecord.Immutable([&newQuestUid](const data::Quest& quest)
  {
    newQuestUid = quest.uid();
  });

  characterRecord.Mutable([newQuestUid](data::Character& character)
  {
    character.quests().emplace_back(newQuestUid);
  });

  protocol::AcCmdCRRegisterQuestOK response{};
  questRecord.Immutable([&response](const data::Quest& quest)
  {
    response.questId    = static_cast<uint16_t>(quest.questId());
    response.progress   = quest.progress();
    response.isCompleted = static_cast<uint8_t>(quest.isCompleted());
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleOpenRandomBox(
  ClientId clientId,
  const protocol::AcCmdCROpenRandomBox& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(clientContext.characterUid);

  protocol::AcCmdCROpenRandomBoxOK response{};

  std::uniform_int_distribution<uint32_t> booleanDistribution(0, 1);

  const bool isPackageReward = booleanDistribution(server::util::GetRandomEngine());

  if (isPackageReward)
  {
    std::uniform_int_distribution<uint32_t> carrotAmountDistribution(20, 100);
    const auto carrotAmount = carrotAmountDistribution(server::util::GetRandomEngine())*10;

    response = {
      .packageId = 0,
      .carrotsObtained = carrotAmount};

    characterRecord.Mutable(
    [this, carrotAmount, &response](data::Character& character)
      {
        character.carrots() += carrotAmount;
        response.newBalance = character.carrots();
      }
    );
  }
  else
  {
    data::Uid uid = data::InvalidUid;
    const auto packageKeysView = std::views::keys(_serverInstance.GetItemRegistry().GetPackages());
    std::vector<data::Tid> possiblePackages;
    std::ranges::copy(packageKeysView, std::back_inserter(possiblePackages));

    std::uniform_int_distribution<uint32_t> randomPackageDistribution(
      0,
      static_cast<uint32_t>(possiblePackages.size()) - 1);
    const auto randomPackageIdx = randomPackageDistribution(server::util::GetRandomEngine());

    const data::Tid PackageTid = possiblePackages[randomPackageIdx];

    const auto packageTemplate = _serverInstance.GetItemRegistry().GetPackage(PackageTid);

    response = {
      .packageId = packageTemplate->packageId,
    };

    //add package to inventory
    characterRecord.Mutable(
      [this, packageTemplate, &uid](data::Character& character)
      {
        uid = _serverInstance.GetItemSystem().AddItem(character,packageTemplate->tid, packageTemplate->count);
      });
  }
  // TODO: figure out how to make the open box window appear after opening
  response.unk0 = command.itemUid;

  // update the box count in inventory
  characterRecord.Mutable([this, &response, command](data::Character& character)
    {
      const auto itemRecord = GetServerInstance().GetDataDirector().GetItem(command.itemUid);
      auto usedItemTid = data::InvalidTid;
      itemRecord.Immutable([&usedItemTid](const data::Item& item)
      {
        usedItemTid = item.tid();
      });
      const auto consumeResult = GetServerInstance().GetItemSystem().ConsumeItem(character, usedItemTid, 1);
      response.unk1 = consumeResult.remainingItemCount;
      const auto itemRecords = _serverInstance.GetDataDirector().GetItemCache().Get(character.inventory());
      protocol::BuildProtocolItems(response.items, *itemRecords);
    }
  );

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleRequestQuestReward(
  ClientId clientId,
  const protocol::AcCmdCRRequestQuestReward& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    clientContext.characterUid);

  protocol::AcCmdCRRequestQuestRewardOK response{};
  response.questTid = command.questTid;
  response.carrotsRewarded = 0;

  // Get the quest registry and quest information
  const auto& questRegistry = _serverInstance.GetQuestRegistry();
  const auto questTemplate = questRegistry.GetQuest(command.questTid);

  if (!questTemplate.has_value())
  {
    spdlog::warn("HandleRequestQuestReward: Quest {} not found in registry", command.questTid);
    return;
  }

  const auto& quest = questTemplate.value();

  // Award rewards to the character
  characterRecord.Mutable([this, &response, &quest, command](data::Character& character)
  {
    // Award items from quest reward ID if it exists
    if (quest.rewardId > 0)
    {
      const auto questReward = _serverInstance.GetQuestRegistry().GetQuestReward(quest.rewardId);
      if (questReward.has_value())
      {
        const auto& reward = questReward.value();

        // Award additional carrots from reward
        if (reward.carrots > 0)
        {
          character.carrots() += reward.carrots;
          response.carrotsRewarded += reward.carrots;
        }

        // Award items from the reward
        for (const auto& rewardItem : reward.items)
        {
          data::Uid itemUid{};
          
          // Check item type to determine if we should use count or duration
          const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(rewardItem.tid);
          if (itemTemplate.has_value() && itemTemplate->type == registry::Item::Type::Temporary)
          {
            // For temporary items, count represents hours, so convert to duration
            itemUid = _serverInstance.GetItemSystem().AddItem(
              character, rewardItem.tid, std::chrono::hours(rewardItem.count));
          }
          else
          {
            itemUid = _serverInstance.GetItemSystem().AddItem(
              character, rewardItem.tid, rewardItem.count);
          }

          const auto itemRecord = _serverInstance.GetDataDirector().GetItem(itemUid);
          itemRecord.Immutable([&response](const data::Item& item)
          {
            auto& protocolItem = response.rewards.items.emplace_back();
            protocol::BuildProtocolItem(protocolItem, item);
          });
        }

        // Set NPC dress effect if specified
        if (reward.keyNpcDress > 0)
        {
          response.npcEffects[0] = {command.npcId, reward.keyNpcDress};
        }
        else
        {
          response.npcEffects[0] = {command.npcId, 1}; // Default effect
        }
      }
      else
      {
        spdlog::warn("HandleRequestQuestReward: Quest reward {} not found for quest {}", 
          quest.rewardId, command.questTid);
        response.npcEffects[0] = {command.npcId, 1}; // Default effect
      }
    }
    else
    {
      // No reward ID, just use default effect
      response.npcEffects[0] = {command.npcId, 1};
    }
  });

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleGiveupQuest(
  ClientId clientId,
  const protocol::AcCmdCRGiveupQuest& command)
{
  //TODO: implement logic

  protocol::AcCmdCRGiveupQuestOK response{
    .questId = command.questId
  };

  _commandServer.QueueCommand<decltype(response)>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleInviteUser(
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

  // By copy
  const auto recipientPresence = clientOpt.value().clientContext.presence;

  // Invites from ranch are more limited, you can only invite characters that are in
  // a ranch to your ranch
  const auto& recipientScene = recipientPresence.scene;
  if (recipientScene == protocol::Presence::Scene::Race)
  {
    // Invoker is in ranch, recipient is in race, should not be possible
    spdlog::warn("Character '{}', who is in a ranch, tried to invite character '{}' to their ranch",
      clientContext.characterUid,
      command.recipientCharacterUid);
    _commandServer.QueueCommand<decltype(cancel)>(clientId, [cancel](){ return cancel; });
    return;
  }

  // Sanity check if character can be invited (is away, online or in waiting room)
  const auto& recipientStatus = clientOpt.value().clientContext.presence.status;
  bool canInvite = recipientStatus == protocol::Status::Away or
    recipientStatus == protocol::Status::Online or
    recipientStatus == protocol::Status::WaitingRoom;

  if (not canInvite)
  {
    // Cannot invite character
    spdlog::warn("Character '{}' tried to invite character '{}' which is not in an invitable state",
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

void RanchDirector::HandleRequestUser(
  ClientId clientId,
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
  const auto userName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    clientContext.characterUid).userName;

  if (not isAdmin)
  {
    spdlog::warn("User '{}'('{}'), which is not an admin, tried to summon character '{}'",
      userName,
      invokerCharacterName,
      command.characterName);
    return;
  }

  protocol::AcCmdCRRequestUserCancel cancel{};
  cancel.force = command.force;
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

  GetServerInstance().GetRaceDirector().NotifySummonCharacter(characterUid, command.force, command.characterName, command.roomUid, command.ranchUid);
  GetServerInstance().GetRanchDirector().SummonCharacter(characterUid, command.force, command.characterName, command.roomUid, command.ranchUid);

  protocol::AcCmdCRRequestUserOK response{};
  response.force = command.force;
  response.characterName = command.characterName;
  response.roomUid = command.roomUid;
  response.ranchUid = command.ranchUid;

  _commandServer.QueueCommand<decltype(response)>(clientId, [response](){ return response; });
}

void RanchDirector::SendDailyQuestNotificationToCharacter(
  const data::Uid characterUid,
  const protocol::AcCmdRCUpdateDailyQuestNotify& updateNotify)
{
  for (const auto& [clientId, clientContext] : _clients)
  {
    if (clientContext.characterUid == characterUid)
    {
      _commandServer.QueueCommand<protocol::AcCmdRCUpdateDailyQuestNotify>(
        clientId, [updateNotify]() { return updateNotify; });

      return;
    }
  }
}

void RanchDirector::HandleBreedingTakeMoney(
  ClientId clientId,
  const protocol::AcCmdCRBreedingTakeMoney& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // Check if claim is validate and successful, by claimUid
  const bool claimSuccessful = GetServerInstance().GetRewardSystem().ClaimReward(
    command.claimUid,
    clientContext.characterUid);

  if (not claimSuccessful)
  {
    spdlog::error(
      "Character '{}' was unsuccessful at claiming '{}'",
      clientContext.characterUid,
      command.claimUid);
    const protocol::AcCmdCRBreedingTakeMoneyCancel cancel{};
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingTakeMoneyCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  protocol::AcCmdCRBreedingTakeMoneyOK response{};
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [&response](const data::Character& character)
    {
      response.carrotBalance = character.carrots();
    });

  _commandServer.QueueCommand<protocol::AcCmdCRBreedingTakeMoneyOK>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleExpandMountSlot(
  ClientId clientId,
  const protocol::AcCmdCRExpandMountSlot& command)
{
  const auto& clientContext = GetClientContext(clientId);
  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // Check if character has expand slot item in inventory, track horse slots
  uint32_t horseSlotCount = 0;
  bool hasItem = false;
  characterRecord.Immutable([this, &hasItem, &horseSlotCount, itemUid = command.itemUid](const data::Character& character)
  {
    horseSlotCount = character.horseSlotCount();
    hasItem = GetServerInstance().GetItemSystem().HasItemInstance(character, itemUid);
  });

  const protocol::AcCmdCRExpandMountSlotCancel cancel{};
  if (not hasItem)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRExpandMountSlotCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  data::Tid itemTid{data::InvalidTid};
  GetServerInstance().GetDataDirector().GetItem(command.itemUid).Immutable(
    [this, &itemTid](const data::Item& item)
    {
      itemTid = item.tid();
    });

  const auto& registryItemResult = GetServerInstance().GetItemRegistry().GetItem(itemTid);
  if (not registryItemResult.has_value())
  {
    _commandServer.QueueCommand<protocol::AcCmdCRExpandMountSlotCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  const registry::Item& registryItem = registryItemResult.value();

  bool isValidSlotExpansionItem =
    registryItem.prerequisiteLevel.has_value() and
    registryItem.prerequisiteLevel.value() == horseSlotCount;

  if (not isValidSlotExpansionItem)
  {
    _commandServer.QueueCommand<protocol::AcCmdCRExpandMountSlotCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  uint8_t newHorseSlotCount = 0;
  characterRecord.Mutable([&newHorseSlotCount](data::Character& character)
  {
    character.horseSlotCount() += 1;
    newHorseSlotCount = static_cast<uint8_t>(character.horseSlotCount());
  });

  const protocol::AcCmdCRExpandMountSlotOK response{
    .mountSlots = newHorseSlotCount};
  _commandServer.QueueCommand<protocol::AcCmdCRExpandMountSlotOK>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleBreedingWishlistAdd(
  ClientId clientId,
  const protocol::AcCmdCRBreedingWishlistAdd& command)
{
  const auto& clientContext = GetClientContext(clientId);

  const auto& cancelResponse = [this](ClientId clientId)
  {
    const protocol::AcCmdCRBreedingWishlistAddCancel cancel{};
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingWishlistAddCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
  };

  // Confirm that the horse exists
  const auto& horseRecord = GetServerInstance().GetDataDirector().GetHorse(command.horseUid);
  if (not horseRecord)
  {
    cancelResponse(clientId);
    return;
  }

  // Confirm that the horse is a stallion
  // TODO: maybe check if a stallion record exists too?
  bool isHorseStallion = false;
  horseRecord.Immutable([&isHorseStallion](const data::Horse& horse)
  {
    isHorseStallion = horse.type() == data::Horse::Type::Stallion;
  });

  if (not isHorseStallion)
  {
    cancelResponse(clientId);
    return;
  }

  // Add horse to character's wishlist
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [horseUid = command.horseUid](data::Character& character)
    {
      character.breedingWishlist().insert(horseUid);
    });

  const protocol::AcCmdCRBreedingWishlistAddOK response{};
  _commandServer.QueueCommand<protocol::AcCmdCRBreedingWishlistAddOK>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleBreedingWishlistDelete(
  ClientId clientId,
  const protocol::AcCmdCRBreedingWishlistDel& command)
{
  const auto& clientContext = GetClientContext(clientId);
  
  // Check that the character has this stallion favourited and then delete
  // No need to check if the horse exists, better to remove from the list (implicit)
  bool success = false;
  GetServerInstance().GetDataDirector().GetCharacter(clientContext.characterUid).Mutable(
    [&success, horseUid = command.horseUid](data::Character& character)
    {
      // Check if this character has the horse in the wishlist
      if (not std::ranges::contains(character.breedingWishlist(), horseUid))
        return;

      // Character has the horse in the wishlist, remove it
      character.breedingWishlist().erase(horseUid);
      success = true;
    });

  if (not success)
  {
    const protocol::AcCmdCRBreedingWishlistDelCancel cancel{};
    _commandServer.QueueCommand<protocol::AcCmdCRBreedingWishlistDelCancel>(
      clientId,
      [cancel]()
      {
        return cancel;
      });
    return;
  }

  const protocol::AcCmdCRBreedingWishlistDelOK response{};
  _commandServer.QueueCommand<protocol::AcCmdCRBreedingWishlistDelOK>(
    clientId,
    [response]()
    {
      return response;
    });
}

void RanchDirector::HandleUpdateAchievementProperty(
  ClientId clientId,
  const protocol::AcCmdCRAchievementUpdateProperty& command)
{
  const auto& clientContext = GetClientContext(clientId);

  // TODO: support other fields
  if (command.propertyKey != 45 or command.propertyValue != "nil")
    return;

  const auto& characterRecord = GetServerInstance().GetDataDirector().GetCharacter(
    clientContext.characterUid);

  // IntroEnd achievement property received
  // Verify prerequisite missions are in place
  static const std::vector<uint16_t> prequisiteMissionIds{24, 31, 32, 33};
  bool areMissionsCompleted = true;
  characterRecord.Immutable(
    [&areMissionsCompleted](const data::Character& character)
    {
      for (const uint16_t missionId : prequisiteMissionIds)
      {
        if (not character.missions().contains(missionId))
        {
          areMissionsCompleted = false;
          break;
        }
      }
    });

  // If prerequisite missions are not completed then intro is not completed
  if (not areMissionsCompleted)
    return;

  characterRecord.Mutable(
    [](data::Character& character)
    {
      character.isIntroCompleted() = true;
    });
}

} // namespace server
