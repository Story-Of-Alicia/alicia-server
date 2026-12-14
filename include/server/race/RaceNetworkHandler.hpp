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

#ifndef ALICIA_SERVER_RACENETWORKHANDLER_HPP
#define ALICIA_SERVER_RACENETWORKHANDLER_HPP

#include "P2dIdPool.hpp"
#include "RaceInstance.hpp"

#include "server/Config.hpp"

#include "server/system/RoomSystem.hpp"
#include "server/tracker/RaceTracker.hpp"

#include "libserver/registry/MagicRegistry.hpp"
#include "libserver/network/command/CommandServer.hpp"
#include "libserver/network/command/proto/CommonMessageDefinitions.hpp"
#include "libserver/network/command/proto/RaceMessageDefinitions.hpp"
#include "libserver/network/command/proto/RanchMessageDefinitions.hpp"
#include "libserver/util/Scheduler.hpp"

#include <random>
#include <unordered_map>

namespace server
{

class ServerInstance;

class RaceNetworkHandler final
  : public CommandServer::EventHandlerInterface
{
public:
  //!
  explicit RaceNetworkHandler(ServerInstance& serverInstance);

  void Initialize();
  void Terminate();
  void Tick();

  void NotifyRoomNameChanged(uint32_t roomUid) noexcept;

  //! Send a RequestUser notification to a character connected to this director.
  void NotifySummonCharacter(
    data::Uid characterUid,
    bool force,
    std::string characterName,
    uint32_t roomUid,
    uint32_t ranchUid) noexcept;

  void SendDailyQuestNotificationToCharacter(
    uint32_t characterUid,
    uint16_t questId,
    const protocol::ObjectiveProgress& objectiveProgress,
    uint32_t carrotsReward,
    protocol::QuestRewardType rewardType,
    uint32_t unk2,
    uint32_t mountExp);

  //! Sends the recurring ranch bonus payout to a character, if connected.
  void SendRanchBonusNotify(
    data::Uid characterUid,
    uint32_t ranchProgress,
    uint32_t carrotsGained);

  void HandleClientConnected(ClientId clientId) override;
  void HandleClientDisconnected(ClientId clientId) override;

  void DisconnectCharacter(data::Uid characterUid);

  //! Get room count.
  //! @return Room count.
  [[nodiscard]] size_t GetRoomCount();

  Config::Race& GetConfig();

  ServerInstance& GetServerInstance();
  CommandServer& GetCommandServer();

  std::optional<ClientId> FindClientIdByCharacterUid(data::Uid characterUid);

  void ApplyMountEquipmentStats(
    tracker::RaceTracker::Racer& racer,
    const std::vector<uint32_t>& equippedTids);

  void RefreshBotsForDifficulty(
    RaceInstance& raceInstance,
    Room& room,
    uint8_t difficulty);

  template <WritableStruct C>
  void Broadcast(
    const RaceInstance& raceInstance,
    const C& command)
  {
    raceInstance.GetRoom(
      [this, command](const Room& room)
      {
        for (const auto& player : room.GetPlayers() | std::views::values)
          _commandServer.QueueCommand<C>(
            player.GetClientId(),
            [command]()
            {
              return command;
            });
      });
  }

  template <WritableStruct C>
  void BroadcastExceptCharacterUid(
    const RaceInstance& raceInstance,
    const C& command,
    data::Uid skipCharacterUid)
  {
    raceInstance.GetRoom(
      [this, command, skipCharacterUid](const Room& room)
      {
        for (const auto& [characterUid, player] : room.GetPlayers())
        {
          if (characterUid == skipCharacterUid)
            continue;

          _commandServer.QueueCommand<C>(
            player.GetClientId(),
            [command]()
            {
              return command;
            });
        }
      });
  }

private:
  enum class EffectVerdict : uint8_t
  {
    Shielded,
    Applied,
    Duplicated,
    Failed
  };

  struct ClientContext
  {
    data::Uid characterUid{data::InvalidUid};
    data::Uid roomUid{data::InvalidUid};
    bool isAuthenticated = false;
    std::string userName;
    data::Clock::time_point nextHorseLuckCheck{};
  };

  race::P2dId GetOrCreateP2dId(ClientId clientId);

  ClientContext& GetClientContext(
    ClientId clientId,
    bool requireAuthorized = true);
  ClientId GetClientIdByCharacterUid(data::Uid characterUid);
  ClientContext& GetClientContextByCharacterUid(data::Uid characterUid);

  //! Returns the racer with the given OID if the client may act for it:
  //! its own racer, or a bot it simulates. Otherwise returns nullptr.
  tracker::RaceTracker::Racer* FindControlledRacer(
    RaceInstance& raceInstance,
    const ClientContext& clientContext,
    tracker::Oid oid);

  //! Returns the client that receives the packets of a racer:
  //! the racer's own client, or for a bot the client simulating it.
  std::optional<ClientId> FindRacerClientId(
    RaceInstance& raceInstance,
    data::Uid racerUid);

  void ScheduleBotMagicCast(
    RaceInstance& raceInstance,
    data::Uid botUid);

  void CastBotMagicItem(
    RaceInstance& raceInstance,
    data::Uid botUid);

  void RunHorseLuckCheck();
  void ScheduleHorseLuckCheck() noexcept;

  RaceInstance& GetRaceInstance(
    const ClientContext& clientContext,
    bool checkRacer = true);

  EffectVerdict ScheduleSkillEffect(
    RaceInstance& raceInstance,
    tracker::Oid attackerId, tracker::Oid targetId,
    const registry::Magic::SlotInfo& magicSlotInfo,
    uint16_t effectInstanceId = 0);

  void QueueEffectExpiry(
    RaceInstance& raceInstance,
    data::Uid targetCharacterUid,
    tracker::Oid targetOid,
    uint32_t effectId,
    const registry::Magic::SlotInfo& magicSlotInfo,
    uint32_t generation,
    uint32_t effectDurationMs);

  void StripEffectsOnAttack(
    RaceInstance& raceInstance,
    tracker::RaceTracker::Racer& targetRacer,
    const registry::Magic::SlotInfo& magicSlotInfo);

  void DrainGauge(
    RaceInstance& raceInstance,
    data::Uid targetCharacterUid,
    tracker::RaceTracker::Racer& targetRacer);

  void RemoveEffect(
    RaceInstance& raceInstance,
    tracker::RaceTracker::Racer& racer,
    uint32_t effectId);

  void AcknowledgeEmptyMagicUse(
    ClientId clientId,
    tracker::Oid characterOid);

  const registry::Magic::SlotInfo& ConsumeCriticalAura(
    RaceInstance& raceInstance,
    tracker::RaceTracker::Racer& racer,
    const registry::Magic::SlotInfo& magicSlotInfo);

  std::vector<tracker::Oid> ResolveMagicTargets(
    RaceInstance& raceInstance,
    const registry::Magic::SlotInfo& magicSlotInfo,
    const std::vector<tracker::Oid>& targetList);

  void ApplyImmediateMagicEffects(
    RaceInstance& raceInstance,
    const tracker::RaceTracker::Racer& racer,
    const registry::Magic::SlotInfo& magicSlotInfo,
    uint16_t effectInstanceId,
    uint16_t obstacleInstanceCount);

  void ReserveMagicTarget(
    RaceInstance& raceInstance,
    tracker::Oid casterOid,
    tracker::Oid targetOid,
    uint16_t effectInstanceId);

  void QueueIceWallExpiry(
    RaceInstance& raceInstance,
    uint32_t magicType,
    uint16_t firstObstacleInstanceId,
    uint16_t obstacleInstanceCount);

  //! Rolls the racer a new magic item and tells the room they are holding it.
  //! The magic gauge is left untouched.
  void GrantMagicItem(
    RaceInstance& raceInstance,
    ClientId clientId,
    data::Uid racerUid,
    data::Uid senderCharacterUid,
    tracker::RaceTracker::Racer& racer);

  //! Hands the attacker a bonus magic item for the hit they just landed,
  //! if their One Plus One potential rolls for it.
  void GrantOnePlusOneMagicItem(
    RaceInstance& raceInstance,
    tracker::Oid attackerOid);

  void StripHeldMagicItem(
    RaceInstance& raceInstance,
    tracker::RaceTracker::Racer& targetRacer);

  void QueueHeldMagicItemStrip(
    RaceInstance& raceInstance,
    data::Uid targetCharacterUid,
    uint32_t generation);

  void HandleEnterRoom(
    ClientId clientId,
    const protocol::AcCmdCREnterRoom& command);

  void HandleChangeRoomOptions(
    ClientId clientId,
    const protocol::AcCmdCRChangeRoomOptions& command);

  void HandleChangeTeam(
    ClientId clientId,
    const protocol::AcCmdCRChangeTeam& command);

  void HandleLeaveRoom(
    ClientId clientId);

  void HandleReadyRace(
  ClientId clientId,
  const protocol::AcCmdCRReadyRace& command);

  void HandleStartRace(
    ClientId clientId,
    const protocol::AcCmdCRStartRace& command);

  void SendStartRaceCancel(
    ClientId clientId,
    protocol::AcCmdCRStartRaceCancel::Reason reason);

  void HandleRaceTimer(
    ClientId clientId,
    const protocol::AcCmdUserRaceTimer& command);

  void HandleLoadingComplete(
    ClientId clientId,
    const protocol::AcCmdCRLoadingComplete& command);

  void HandleUserRaceFinal(
    ClientId clientId,
    const protocol::AcCmdUserRaceFinal& command);

  void HandleRaceResult(
    ClientId clientId,
    const protocol::AcCmdCRRaceResult& command);

  void HandleP2PRaceResult(
    ClientId clientId,
    const protocol::AcCmdCRP2PResult& command);

  void HandleP2PUserRaceResult(
    ClientId clientId,
    const protocol::AcCmdUserRaceP2PResult& command);

  void HandleAwardStart(
    ClientId clientId,
    const protocol::AcCmdCRAwardStart& command);

  void HandleAwardEnd(
    ClientId clientId,
    const protocol::AcCmdCRAwardEnd& command);

  void HandleStarPointGet(
    ClientId clientId,
    const protocol::AcCmdCRStarPointGet& command);

  void HandleMountInjuryPlayEvent(
    ClientId clientId,
    const protocol::AcCmdCRMountInjuryPlayEvent& command);

  void ScheduleHorseInjury(
    tracker::RaceTracker::Racer& racer,
    uint32_t characterLevel,
    const data::Horse& horse);

  void TryInjureHorse(
    RaceInstance& raceInstance,
    data::Uid characterUid,
    uint32_t playEvent,
    bool isServerCheck);

  void HandleRequestSpur(
    ClientId clientId,
    const protocol::AcCmdCRRequestSpur& command);

  void HandleHurdleClearResult(
    ClientId clientId,
    const protocol::AcCmdCRHurdleClearResult& command);

  void HandleStartingRate(
    ClientId clientId,
    const protocol::AcCmdCRStartingRate& command);

  void HandleRaceUserPos(
    ClientId clientId,
    const protocol::AcCmdUserRaceUpdatePos& command);

  void HandleChat(
    ClientId clientId,
    const protocol::AcCmdCRChat& command);

  void HandleRelayCommand(
    ClientId clientId,
    const protocol::AcCmdCRRelayCommand& command);

  void HandleRelay(
    ClientId clientId,
    const protocol::AcCmdCRRelay& command);

  void HandleUserRaceActivateInteractiveEvent(
    ClientId clientId,
    const protocol::AcCmdUserRaceActivateInteractiveEvent& command);

  void HandleUserRaceActivateEvent(
    ClientId clientId,
    const protocol::AcCmdUserRaceActivateEvent& command);

  void HandleUserRaceDeactivateEvent(
    ClientId clientId,
    const protocol::AcCmdUserRaceDeactivateEvent& command);

  void HandleRequestMagicItem(
    ClientId clientId,
    const protocol::AcCmdCRRequestMagicItem& command);

  void HandleUseMagicItem(
    ClientId clientId,
    const protocol::AcCmdCRUseMagicItem& command);

  void HandleUserRaceItemGet(
    ClientId clientId,
    const protocol::AcCmdUserRaceItemGet& command);

  // Magic Targeting Commands for Bolt System
  void HandleStartMagicTarget(
    ClientId clientId,
    const protocol::AcCmdCRStartMagicTarget& command);

  void HandleChangeMagicTarget(
    ClientId clientId,
    const protocol::AcCmdCRChangeMagicTarget& command);

  void HandleChangeSkillCardPresetId(
    ClientId clientId,
    const protocol::AcCmdCRChangeSkillCardPresetID& command);

  // Note: HandleActivateSkillEffect commented out due to build issues
  void HandleActivateSkillEffect(
    ClientId clientId,
    const protocol::AcCmdCRActivateSkillEffect& command);

  void HandleOpCmd(
    ClientId clientId,
    const protocol::AcCmdCROpCmd& command);

  //! Race clients can invite characters from ranch or other race rooms.
  void HandleInviteUser(
    ClientId clientId,
    const protocol::AcCmdCRInviteUser& command);

  void HandleRequestUser(
    ClientId clientId,
    const protocol::AcCmdCRRequestUser& command);

  void HandleKickUser(
    ClientId clientId,
    const protocol::AcCmdCRKick& command);

  //! Handles the team gauges in team races only.
  void HandleTeamGauge(ClientId clientId);

  void HandleTriggerizeAct(
    ClientId clientId,
    const protocol::AcCmdCRTriggerizeAct& command);

  void HandleGameCreateClientItem(
    ClientId clientId,
    const protocol::AcCmdCRGameCreateClientItem& command);

  void HandleMissionEvent(
    ClientId clientId,
    const protocol::AcCmdRCMissionEvent& command);

  void HandleRestartRace(
    ClientId clientId,
    const protocol::AcCmdCRRestartRace& command);

  //! A scheduler instance.
  Scheduler _scheduler;
  //! A server instance.
  ServerInstance& _serverInstance;
  //! A command server instance.
  CommandServer _commandServer;
  //! A map of all client contexts.
  std::unordered_map<ClientId, ClientContext> _clients;
  //! sweeps that run over the clients on the tick thread.
  std::mutex _clientsMutex;
  //! A map of all p2ds for UDP relay.
  std::unordered_map<ClientId, race::P2dId> _p2dIds;
  //! A pool for active race clients with P2dIds.
  race::P2dIdPool _p2dIdPool;

  std::mutex _raceInstancesMutex;
  //! A map of all race instanced indexed by room UIDs.
  std::unordered_map<uint32_t, RaceInstance> _raceInstances;
};

} // namespace server

#endif // ALICIA_SERVER_RACENETWORKHANDLER_HPP
