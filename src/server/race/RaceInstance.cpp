/**
 * Alicia Server - dedicated server software
 * Copyright (C) 2026 Story Of Alicia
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

#include "server/ServerInstance.hpp"

#include "server/race/MagicSystem.hpp"
#include "server/race/RaceInstance.hpp"
#include "server/race/RaceNetworkHandler.hpp"

#include <libserver/data/helper/ProtocolHelper.hpp>
#include <libserver/util/Util.hpp>

#include <spdlog/spdlog.h>
#include <spdlog/fmt/ranges.h>

#include <algorithm>
#include <array>
#include <tuple>
#include <format>
#include <limits>
#include <optional>
#include <random>
#include <utility>

namespace server
{

namespace
{

constexpr registry::MapBlockId AllMapsCourseId = 10000;
constexpr registry::MapBlockId NewMapsCourseId = 10001;
constexpr registry::MapBlockId HotMapsCourseId = 10002;

} // anon namespace

RaceInstance::RaceInstance(
  RaceNetworkHandler& raceDirector,
  const uint32_t roomUid)
  : _roomUid(roomUid)
  , _raceNetworkHandler(raceDirector)
{

}

void RaceInstance::GetRoom(const std::function<void(Room&)>& consumer)
{
  _raceNetworkHandler.GetServerInstance().GetRoomSystem().GetRoom(
    _roomUid,
    consumer);
}

void RaceInstance::GetRoom(const std::function<void(const Room&)>& consumer) const
{
  _raceNetworkHandler.GetServerInstance().GetRoomSystem().GetRoom(
    _roomUid,
    consumer);
}

bool RaceInstance::Start(
  const Parameters& parameters)
{
  _parameters = parameters;

  try
  {
    PrepareGameMode();
    PrepareMap();
  }
  catch (const std::runtime_error& e)
  {
    spdlog::error("Failed to start race instance: {}", e.what());
    return false;
  }

  _stage = Stage::Loading;
  _loadingStartTimePoint = Clock::now();
  // todo: configurable loading timeout
  _stageTimeoutTimePoint = _loadingStartTimePoint+ std::chrono::seconds(60);

  return true;
}

void RaceInstance::Stop()
{
  protocol::AcCmdRCRaceResultNotify raceResult{};

  using Team = tracker::RaceTracker::Racer::Team;
  using State = tracker::RaceTracker::Racer::State;

  // Determine winning team (team of the first finisher).
  // Solo/FFA leaves `winningTeam` as Solo.
  Team winningTeam = Team::Solo;
  if (_parameters.teamMode == protocol::TeamMode::Team)
  {
    uint32_t best = tracker::InvalidCourseTime;
    for (const auto& racer : _tracker.GetRacers() | std::views::values)
    {
      if (racer.state != State::Disconnected
        && racer.courseTime != tracker::InvalidCourseTime
        && racer.courseTime < best)
      {
        best = racer.courseTime;
        winningTeam = racer.team;
      }
    }
  }

  uint8_t npcDifficulty = 0;
  uint32_t bestTrainingCourseTime = tracker::InvalidCourseTime;
  bool unlockedNewDifficulty = false;
  if (this->IsTraining())
  {
    this->GetRoom([&npcDifficulty](const Room& room)
    {
      npcDifficulty = room.GetRoomSnapshot().details.npcDifficulty;
    });

    for (const auto& racer : _tracker.GetRacers() | std::views::values)
    {
      if (racer.state != State::Disconnected
        && racer.courseTime < bestTrainingCourseTime)
      {
        bestTrainingCourseTime = racer.courseTime;
      }
    }
  }

  // Horses whose minor injury healed with this race.
  std::vector<protocol::AcCmdRCUpdateMountInfoNotify> naturallyHealed;

  // Build the score board.
  for (const auto& [characterUid, racer] : _tracker.GetRacers())
  {
    // Bots have no character record; they are listed but get no rewards.
    if (racer.IsBot())
    {
      auto& score = raceResult.scores.emplace_back();
      if (racer.state != State::Disconnected)
        score.bitset = protocol::AcCmdRCRaceResultNotify::ScoreInfo::Bitset::Connected;
      score.courseTime = racer.state != State::Disconnected
        ? racer.courseTime
        : tracker::InvalidCourseTime;
      score.teamColor = racer.team;
      score.uid = characterUid;
      score.name = racer.botConfig->name;
      score.level = 1;
      continue;
    }

    const auto characterRecord = _raceNetworkHandler.GetServerInstance().GetDataDirector().GetCharacter(
      characterUid);
    if (not characterRecord.IsAvailable())
    {
      spdlog::warn("Room {} skipping race result for character {}: record unavailable",
        GetRoomUid(), characterUid);
      continue;
    }

    auto& score = raceResult.scores.emplace_back();

    // todo: figure out the other bit set values

    if (racer.state != State::Disconnected)
    {
      score.bitset = protocol::AcCmdRCRaceResultNotify::ScoreInfo::Bitset::Connected;
    }

    // If the player has disconnected
    score.courseTime = racer.state != State::Disconnected
      ? racer.courseTime
      : tracker::InvalidCourseTime;

    score.teamColor = racer.team;

    if (this->IsTraining())
    {
      score.raceRecord.mapBlockId = static_cast<uint16_t>(this->GetMapBlockId());
      score.raceRecord.gameMode = _parameters.gameMode;
      score.raceRecord.teamMode = _parameters.teamMode;

      // Level 0 is a time trial without bots, there is nothing to clear.
      if (npcDifficulty >= 1
        && racer.courseTime != tracker::InvalidCourseTime
        && racer.courseTime == bestTrainingCourseTime)
      {
        score.raceRecord.trainingRecord.clearedDifficulty = npcDifficulty;
        score.trainingCarrotReward = _raceNetworkHandler.GetServerInstance()
          .GetAiRiderRegistry()
          .GetClearRewardCarrots(npcDifficulty);
      }
    }

    static constexpr uint32_t BaseExpReward = 420;
    static constexpr uint32_t BaseCarrotReward = 2500;

    score.experience = BaseExpReward;
    score.carrots = BaseCarrotReward;

    {
      // Multiplier as a percentage (example 100%)
      constexpr uint32_t CarrotExpMultiplierKey = 18;
      constexpr float DefaultCarrotExpMultiplier = 1.0f;
      const auto& carrotExpMultiplierOpt = _raceNetworkHandler.GetServerInstance()
        .GetSystemContentRegistry()
        .GetValue(CarrotExpMultiplierKey);

      const float systemMultiplier = carrotExpMultiplierOpt.has_value() ?
          carrotExpMultiplierOpt.value() / 100.0f :
          DefaultCarrotExpMultiplier;

      using BonusCourseType = protocol::BonusCourseType;
      using Bitset = protocol::AcCmdRCRaceResultNotify::ScoreInfo::Bitset;

      // Apply rewards only if player has finished the race
      if (racer.courseTime != tracker::InvalidCourseTime)
      {
        // TODO: put these in the config
        constexpr float EventCarrotMultiplier = 1.5f;
        constexpr float EventExpMultiplier = 2.0f;

        // Apply carrots
        if (_bonusCourseType == BonusCourseType::Carrots || _bonusCourseType == BonusCourseType::CarrotsAndExperience)
        {
          score.carrots = static_cast<uint32_t>(
            static_cast<float>(score.carrots) * systemMultiplier * EventCarrotMultiplier);
          score.bitset = static_cast<Bitset>(
            score.bitset | Bitset::EventBonusCarrots);
        }
        else
        {
          score.carrots = static_cast<uint32_t>(
            static_cast<float>(score.carrots) * systemMultiplier);
        }

        // Apply experience/bonus experience
        if (_bonusCourseType == BonusCourseType::Experience || _bonusCourseType == BonusCourseType::CarrotsAndExperience)
        {
          score.experience = static_cast<uint32_t>(
            static_cast<float>(score.experience) * EventExpMultiplier);
          score.bitset = static_cast<Bitset>(
            score.bitset | Bitset::EventBonusExperience);
        }
        else
        {
          // TODO: Apply bonus carrots only for now, do not touch exp
        }
      }
    }

    characterRecord.Mutable([this, &score, &racer, npcDifficulty, bestTrainingCourseTime, &unlockedNewDifficulty, &naturallyHealed](data::Character& character)
    {
      character.carrots() += score.carrots;
      character.experience() += score.experience;

      if (this->IsTraining()
        && npcDifficulty >= 1
        && racer.courseTime != tracker::InvalidCourseTime
        && racer.courseTime == bestTrainingCourseTime)
      {
        const auto mapBlockId = static_cast<uint32_t>(this->GetMapBlockId());
        const auto gameMode = static_cast<uint8_t>(_parameters.gameMode);

        auto& trainingRecords = character.trainingRecords();
        const auto recordIter = std::ranges::find_if(
          trainingRecords,
          [mapBlockId, gameMode](const auto& record)
          {
            return record.mapBlockId == mapBlockId && record.gameMode == gameMode;
          });

        if (recordIter == trainingRecords.end())
        {
          trainingRecords.push_back(data::Character::TrainingRecord{
            .mapBlockId = mapBlockId,
            .gameMode = gameMode,
            .clearedDifficulty = npcDifficulty});
          unlockedNewDifficulty = true;
        }
        else if (npcDifficulty > recordIter->clearedDifficulty)
        {
          recordIter->clearedDifficulty = npcDifficulty;
          unlockedNewDifficulty = true;
        }
      }

      const uint32_t newLevel = _raceNetworkHandler.GetServerInstance().GetCharacterRegistry().GetLevelForExp(character.experience());
      if (newLevel > character.level())
      {
        character.level() = newLevel;
        score.bitset = static_cast<protocol::AcCmdRCRaceResultNotify::ScoreInfo::Bitset>(
          score.bitset | protocol::AcCmdRCRaceResultNotify::ScoreInfo::Bitset::LevelUp);
      }

      //populate the score info with the character data
      score.uid = character.uid();
      score.name = character.name();
      score.level = character.level();
      score.levelProgress = character.experience();

      const auto horseRecord = _raceNetworkHandler.GetServerInstance().GetDataDirector().GetHorse(
        character.mountUid());
      if (not horseRecord.IsAvailable())
        return;

      horseRecord.Mutable(
        [this, &score, &racer, &naturallyHealed, characterUid = character.uid(),
          characterLevel = character.level()](data::Horse& horse)
        {
          score.mountName = horse.name();
          score.horseClass = static_cast<uint8_t>(horse.clazz());
          score.horseClassProgress = horse.clazzProgress();
          score.growthPoints = static_cast<uint16_t>(horse.growthPoints());
          // TODO: Implement PC Bang status check for racers
          constexpr bool isPcBang = false;
          score.staminaDecRatio = isPcBang ? 50 : 100;

          if (racer.state == State::Disconnected)
            return;

          // Racer is not disconnected, apply race condition reductions
          _raceNetworkHandler.GetServerInstance().GetHorseSystem().ApplyPostRaceHorseConditionDebuffs(
            horse,
            characterLevel,
            score.staminaDecRatio);

          if (not racer.injuredHorse
            && HorseSystem::CountDownInjuryHealing(horse, 1))
          {
            auto& notify = naturallyHealed.emplace_back(
              protocol::AcCmdRCUpdateMountInfoNotify{
                .characterUid = characterUid,
                .action = protocol::AcCmdRCUpdateMountInfoNotify::Action::NaturalHealingInjury});
            protocol::BuildProtocolHorse(notify.horse, horse);
          }
        });
    });
  }

  // Sort: winning team first, then by result state, then by courseTime ascending.
  std::ranges::sort(raceResult.scores, [winningTeam](const auto& a, const auto& b)
  {
    auto priority = [winningTeam](const auto& score)
    {
      using ScoreInfo = protocol::AcCmdRCRaceResultNotify::ScoreInfo;

      const uint32_t bitset = static_cast<uint32_t>(score.bitset);
      const bool isConnected = (bitset & static_cast<uint32_t>(
        ScoreInfo::Bitset::Connected)) != 0;
      const bool hasValidTime = score.courseTime < tracker::InvalidCourseTime;

      // Connected racers with no valid finish time are time-over/DNF and should rank
      // below timed finishers but above disconnected racers.
      const auto resultRank = not isConnected ? 2 : hasValidTime ? 0 : 1;

      return std::make_tuple(
        score.teamColor != winningTeam ? 1 : 0,
        resultRank,
        score.courseTime);
    };
    return priority(a) < priority(b);
  });

  // Broadcast the race result
  _raceNetworkHandler.Broadcast(*this, raceResult);

  if (unlockedNewDifficulty && npcDifficulty < 4)
  {
    _pendingDifficultyAdvance = PendingDifficultyAdvance{
      .nextDifficulty = static_cast<uint8_t>(npcDifficulty + 1),
      .mapBlockId = static_cast<uint16_t>(this->GetMapBlockId())};
  }

  for (const auto& notify : naturallyHealed)
  {
    const auto clientId = _raceNetworkHandler.FindClientIdByCharacterUid(notify.characterUid);
    if (not clientId)
      continue;

    _raceNetworkHandler.GetCommandServer().QueueCommand<protocol::AcCmdRCUpdateMountInfoNotify>(
      *clientId,
      [notify]()
      {
        return notify;
      });
  }

  // The race counts towards every racer's ranch bonus, which pays out on each
  // twentieth race. The client expects the update to follow the race result.
  auto& ranchManagementSystem = _raceNetworkHandler.GetServerInstance()
    .GetRanchManagementSystem();

  for (const auto& [characterUid, racer] : _tracker.GetRacers())
  {
    // skip bots
    if (racer.IsBot())
      continue;

    const auto payout = ranchManagementSystem.RecordRaceCompletion(characterUid);
    if (not payout)
      continue;

    uint32_t ranchProgress = 0;
    _raceNetworkHandler.GetServerInstance().GetDataDirector().GetCharacter(
      characterUid).Immutable(
        [&ranchProgress](const data::Character& character)
        {
          ranchProgress = character.ranchManagement.ranchExperience();
        });

    _raceNetworkHandler.SendRanchBonusNotify(
      characterUid, ranchProgress, payout->carrots);
  }

  // Assign room master to the first-place finisher.
  if (not raceResult.scores.empty())
  {
    data::Uid newMasterUid = raceResult.scores[0].uid;
    std::string newMasterName = raceResult.scores[0].name;

    const data::Uid winnerUid = raceResult.scores[0].uid;
    const bool isTeamRace = _parameters.teamMode == protocol::TeamMode::Team;
    const Room::Player::Team winnerTeam =
      winningTeam == Team::Red ? Room::Player::Team::Red
      : winningTeam == Team::Blue ? Room::Player::Team::Blue
      : Room::Player::Team::Solo;
    const bool raceHadWinner =
      raceResult.scores[0].courseTime != tracker::InvalidCourseTime
      && (not isTeamRace || winnerTeam != Room::Player::Team::Solo);

    if (raceHadWinner)
    {
      this->GetRoom(
        [winnerUid, winnerTeam, isTeamRace](Room& room)
        {
          // Winning a race you were alone in does not build a streak.
          if (room.GetPlayerCount() < 2)
            return;

          const auto extend = [](const uint16_t count)
          {
            return count < std::numeric_limits<uint16_t>::max()
              ? static_cast<uint16_t>(count + 1)
              : count;
          };

          auto& winStreak = room.GetWinStreak();
          if (isTeamRace)
          {
            winStreak.teamWins = winStreak.team == winnerTeam
              ? extend(winStreak.teamWins)
              : 1;
            winStreak.team = winnerTeam;
          }
          else
          {
            winStreak.characterWins = winStreak.characterUid == winnerUid
              ? extend(winStreak.characterWins)
              : 1;
            winStreak.characterUid = winnerUid;
          }
        });
    }

    this->GetRoom(
      [&newMasterUid, &newMasterName, scores = raceResult.scores](Room& room)
      {
        // Check if room even has players
        if (room.GetPlayerCount() < 1)
        {
          // TODO: mark room for delete
          newMasterUid = data::InvalidUid;
          return;
        }

        // Get room details to update
        auto& details = room.GetRoomDetails();

        // Check if room has this player
        if (room.HasPlayer(newMasterUid))
        {
          // New master exists in room
          details.masterUid = newMasterUid;
          return;
        }

        // New master left, proceed with the scores list
        // and assign until none found
        for (const auto& score : scores)
        {
          // Check that this next best player is in room
          if (not room.HasPlayer(score.uid))
            continue;

          // Character is in room, set room master to new uid
          newMasterUid = details.masterUid = score.uid;
          newMasterName = score.name;
          return;
        }

        // No characters available for room master (how?)
        newMasterUid = data::InvalidUid;
      });

    if (newMasterUid != data::InvalidUid)
    {
      const auto userName = _raceNetworkHandler.GetServerInstance().GetLobbyDirector().GetUserByCharacterUid(
        newMasterUid).userName;
      spdlog::info("Player {} ({}) has won the match and is now master of [Room {}]",
        userName,
        newMasterName,
        this->GetRoomUid());

      const protocol::AcCmdCRChangeMasterNotify masterNotify{
        .masterUid = newMasterUid};
      _raceNetworkHandler.Broadcast(*this, masterNotify);
    }
  }

  // Clear the ready state of all of the players and update their balances.
  this->GetRoom(
    [this](Room& room)
    {
      room.SetRoomPlaying(false);
      for (auto& [uid, player] : room.GetPlayers())
      {
        // Set racer's ready state to false
        room.GetPlayer(uid).SetReady(false);

        // Update this racer's carrot balance
        protocol::AcCmdRCUpdateGameMoney updateGameMoney{};
        _raceNetworkHandler.GetServerInstance().GetDataDirector().GetCharacter(uid).Immutable(
          [&updateGameMoney](const data::Character& character)
          {
            updateGameMoney.carrotBalance = character.carrots();
          });

        _raceNetworkHandler.GetCommandServer().QueueCommand<protocol::AcCmdRCUpdateGameMoney>(
          player.GetClientId(),
          [updateGameMoney]()
          {
            return updateGameMoney;
          });
      }
    });
}

void RaceInstance::Tick()
{
  try
  {
    // Stage tick
    switch (_stage)
    {
      case Stage::Waiting:
        // Do nothing on waiting stage
        break;
      case Stage::Loading:
        // Process rooms which are loading
        this->TickLoading();
        break;
      case Stage::Racing:
        // Process rooms which are racing
        this->TickRacing();
        break;
      case Stage::Finishing:
        // Process rooms which are finishing
        this->TickFinishing();
        break;
    }
  }
  catch (const std::exception& x)
  {
    spdlog::error("Exception ticking race instance {} stage: {}", GetRoomUid(), x.what());
  }

  try
  {
    // Post-stage tick
    switch (_stage)
    {
      case Stage::Waiting:
        break;
      case Stage::Loading:
        break;
      case Stage::Racing:
        this->TickActiveRaceContent();
        break;
      case Stage::Finishing:
        this->TickActiveRaceContent();
        break;
    }
  }
  catch (const std::exception& x)
  {
    spdlog::error("Exception ticking race instance {} post-stage: {}", GetRoomUid(), x.what());
  }
}

uint32_t RaceInstance::GetRoomUid()
{
  return _roomUid;
}

const RaceInstance::Parameters& RaceInstance::GetParameters() const
{
  return _parameters;
}

RaceInstance::Parameters& RaceInstance::GetParameters()
{
  return _parameters;
}

registry::GameModeId RaceInstance::GetGameModeId() const
{
  return _gameModeId;
}

registry::MapBlockId RaceInstance::GetMapBlockId() const
{
  return _mapBlockId;
}

std::chrono::steady_clock::time_point RaceInstance::GetLoadingStartTimePoint() const noexcept
{
  return _loadingStartTimePoint;
}

uint64_t RaceInstance::ToRaceClock(const Clock::time_point timePoint) const noexcept
{
  if (_loadingStartTimePoint == Clock::time_point::max()
    || timePoint <= _loadingStartTimePoint)
  {
    return 0;
  }

  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(
      timePoint - _loadingStartTimePoint).count() / 100);
}

std::chrono::steady_clock::time_point RaceInstance::GetRaceStartTimePoint() const noexcept
{
  return _raceStartTimePoint;
}

RaceInstance::Stage RaceInstance::GetStage() const noexcept
{
  return _stage;
}

std::chrono::steady_clock::time_point RaceInstance::GetStageTimeoutTimePoint() const noexcept
{
  return _stageTimeoutTimePoint;
}

tracker::RaceTracker& RaceInstance::GetTracker()
{
  return _tracker;
}

const tracker::RaceTracker& RaceInstance::GetTracker() const
{
  return _tracker;
}

protocol::BonusCourseType RaceInstance::GetBonusCourseType() const noexcept
{
  return _bonusCourseType;
}

void RaceInstance::SetBonusCourseType(const protocol::BonusCourseType type) noexcept
{
  _bonusCourseType = type;
}

data::Uid RaceInstance::GetBotControllerUid() const noexcept
{
  return _botControllerUid;
}

void RaceInstance::SetObservers(const std::unordered_set<data::Uid>& observers)
{
  _loadingObservers = observers;

  _observerItemDecks.clear();
  _observers.clear();
  for (const data::Uid characterUid : observers)
    _observers.emplace(characterUid, _tracker.ReserveCharacterOid());
}

const std::unordered_map<data::Uid, tracker::Oid>& RaceInstance::GetObservers() const noexcept
{
  return _observers;
}

void RaceInstance::RemoveObserver(const data::Uid characterUid)
{
  _observers.erase(characterUid);
  _loadingObservers.erase(characterUid);
  _observerItemDecks.erase(characterUid);
}

void RaceInstance::SetObserverLoaded(const data::Uid characterUid)
{
  _loadingObservers.erase(characterUid);
}

void RaceInstance::RespawnItemDeckForObservers(const tracker::Oid itemDeckOid)
{
  for (auto& spawnedItemDecks : _observerItemDecks | std::views::values)
    spawnedItemDecks.erase(itemDeckOid);
}

std::optional<RaceInstance::PendingDifficultyAdvance> RaceInstance::TakePendingDifficultyAdvance() noexcept
{
  const auto pending = _pendingDifficultyAdvance;
  _pendingDifficultyAdvance.reset();
  return pending;
}

void RaceInstance::TickLoading()
{
  // Determine whether all racers have started racing.
  const bool allRacersLoaded = std::ranges::all_of(
    std::views::values(_tracker.GetRacers()),
    [](const tracker::RaceTracker::Racer& racer)
    {
      return racer.state == tracker::RaceTracker::Racer::State::Racing
        || racer.state == tracker::RaceTracker::Racer::State::Disconnected;
    });

  const bool loadTimeoutReached = std::chrono::steady_clock::now() >= _stageTimeoutTimePoint;

  // If not all the racers have loaded yet and the timeout has not been reached yet
  // do not start the race.
  if (not allRacersLoaded && not loadTimeoutReached)
    return;

  // Give the observers a while to load as well, so that they do not miss the start.
  constexpr std::chrono::seconds ObserverLoadingTimeout{20};
  const bool observerTimeoutReached =
    Clock::now() >= _loadingStartTimePoint + ObserverLoadingTimeout;
  if (not _loadingObservers.empty() && not observerTimeoutReached && not loadTimeoutReached)
    return;

  if (loadTimeoutReached)
  {
    spdlog::warn("Room {} has reached the loading timeout threshold",
      this->GetRoomUid());
  }

  for (auto& racer : _tracker.GetRacers() | std::views::values)
  {
    // todo: handle the players that did not load in to the race.
    // for now just consider them disconnected
    if (racer.state != tracker::RaceTracker::Racer::State::Racing)
      racer.state = tracker::RaceTracker::Racer::State::Disconnected;
  }

  const auto& mapBlockTemplate = _raceNetworkHandler
    .GetServerInstance()
    .GetCourseRegistry()
    .GetMapBlockInfo(GetMapBlockId());

  // Switch to the racing stage and set the timeout time point.
  _stage = Stage::Racing;

  {
    std::map<uint32_t, uint16_t> racerMappings{};
    for (const auto& [characterUid, racer] : _tracker.GetRacers())
    {
      if (racer.state != tracker::RaceTracker::Racer::State::Racing)
        continue;
      racerMappings.try_emplace(characterUid, racer.oid);
    }

    spdlog::info(
      "Room {} transitioned from loading to racing. Active racers (uid -> oid): {}",
      this->GetRoomUid(),
      racerMappings);
  }

  if (_parameters.teamMode == protocol::TeamMode::Single)
    _stageTimeoutTimePoint = Clock::time_point::max();
  else
    _stageTimeoutTimePoint = std::chrono::steady_clock::now() + std::chrono::seconds(
      mapBlockTemplate.timeLimit);

  // Set up the race start time point.
  const auto now = std::chrono::steady_clock::now();
  _raceStartTimePoint = now + std::chrono::seconds(
    mapBlockTemplate.waitTime);

  const protocol::AcCmdUserRaceCountdown raceCountdown{
    .raceStartTimestamp = ToRaceClock(_raceStartTimePoint)};

  // Broadcast the race countdown.
  _raceNetworkHandler.Broadcast(*this, raceCountdown);

  // The movement is sent through the UDP relay, just like between the racers.
  // Have the racers also send it through this server, in case it does not reach the observers.
  // The clients reset this after each race.
  if (not _observers.empty())
  {
    this->GetRoom([this](const Room& room)
    {
      for (const auto& [characterUid, player] : room.GetPlayers())
      {
        if (not _tracker.IsRacer(characterUid))
          continue;

        const protocol::AcCmdCRRelayCommandNotify relayNotify{};
        _raceNetworkHandler.GetCommandServer().QueueCommand<decltype(relayNotify)>(
          player.GetClientId(),
          [relayNotify]()
          {
            return relayNotify;
          });
      }
    });
  }
}

void RaceInstance::TickRacing()
{
  const bool raceTimeoutReached = std::chrono::steady_clock::now() >= _stageTimeoutTimePoint;

  const bool isFinishing = std::ranges::any_of(
    std::views::values(_tracker.GetRacers()),
    [](const tracker::RaceTracker::Racer& racer)
    {
      return racer.state == tracker::RaceTracker::Racer::State::Finishing;
    });

  // If the race is not finishing and the timeout was not reached
  // do not finish the race.
  if (not isFinishing && not raceTimeoutReached)
    return;

  _stage = Stage::Finishing;
  _stageTimeoutTimePoint = std::chrono::steady_clock::now() + std::chrono::seconds(15);

  // If the race timeout was reached notify the clients about the finale.
  if (not raceTimeoutReached)
    return;

  // Broadcast the race final (only to participants and observers).
  this->GetRoom([this](const Room& room)
  {
    for (const auto& [characterUid, player] : room.GetPlayers())
    {
      const bool isParticipant = _tracker.IsRacer(characterUid)
        || _observers.contains(characterUid);
      if (not isParticipant)
        continue;

      const protocol::AcCmdUserRaceFinalNotify notify{};
      _raceNetworkHandler.GetCommandServer().QueueCommand<decltype(notify)>(
        player.GetClientId(),
        [notify]()
        {
          return notify;
        });
    }
  });
}

void RaceInstance::TickFinishing()
{
  // Determine whether all racers have finished.
  const bool allRacersFinished = std::ranges::all_of(
    std::views::values(_tracker.GetRacers()),
    [](const tracker::RaceTracker::Racer& racer)
    {
      return racer.state == tracker::RaceTracker::Racer::State::Finishing
        || racer.state == tracker::RaceTracker::Racer::State::Disconnected;
    });

  const bool finishTimeoutReached = std::chrono::steady_clock::now() >= _stageTimeoutTimePoint;

  // If not all the racers have finished yet and the timeout has not been reached yet
  // do not finish the race.
  if (not allRacersFinished && not finishTimeoutReached)
    return;

  if (finishTimeoutReached)
  {
    spdlog::warn("Room {} has reached the race timeout threshold",
      this->GetRoomUid());
  }

  _stage = Stage::Waiting;
  Stop();
}

void RaceInstance::TickActiveRaceContent()
{
  // Tick active race content
  this->TickItemSpawners();
  this->TickObserverItemSpawners();
  if (_parameters.gameMode != protocol::GameMode::Mission and
      this->GetGameModeId() == static_cast<registry::GameModeId>(protocol::GameMode::Magic))
  {
    // Tick magic gauge
    this->TickMagicGauge();
  }
}

void RaceInstance::TickItemSpawners()
{
  constexpr double ItemSpawnDistanceThreshold = 90.0;

  const auto processItemSpawn = [&](
    ClientId clientId,
    tracker::RaceTracker::Racer& racer,
    const tracker::Oid oid,
    const uint32_t itemType,
    const protocol::Vector3& position,
    const uint32_t spawnStyle = 0)
  {
    const auto distance = (racer.worldPosition - position).Length();

    const bool isInProximity = distance < ItemSpawnDistanceThreshold;
    const bool isAlreadyTracked = racer.trackedDecks.contains(oid);

    if (isAlreadyTracked)
    {
      if (not isInProximity)
        racer.trackedDecks.erase(oid);

      return;
    }

    // If item is not in proximity or this is not the first pass
    // then do not trigger item spawn
    if (not isInProximity and not this->GetTracker().firstPassItemSpawn)
      return;

    const protocol::AcCmdRCCreateItem spawn{
      .itemId = oid,
      .itemType = itemType,
      .position = position,
      .spawnStyle = spawnStyle,
      .spawnerId = 0,
      .sizeLevel = 0};

    racer.trackedDecks.insert(oid);
    _raceNetworkHandler.GetCommandServer().QueueCommand<decltype(spawn)>(
      clientId,
      [spawn]()
      {
        return spawn;
      });
  };

  std::optional<ClientId> botControllerClientId;
  if (this->GetBotControllerUid() != data::InvalidUid)
    botControllerClientId = _raceNetworkHandler.FindClientIdByCharacterUid(
      this->GetBotControllerUid());

  // Loop through each player in the room
  this->GetRoom([this, &processItemSpawn, &botControllerClientId](Room& room)
  {
    for (auto& [characterUid, racer] : this->GetTracker().GetRacers())
    {
      ClientId clientId{};
      if (racer.IsBot())
      {
        // Bots are simulated by the controller and leave the race with it.
        if (not botControllerClientId.has_value()
          || racer.state == tracker::RaceTracker::Racer::State::Disconnected)
        {
          continue;
        }

        clientId = *botControllerClientId;
      }
      else
      {
        if (not room.HasPlayer(characterUid))
          continue;

        clientId = room.GetPlayer(characterUid).GetClientId();
      }

      for (const auto& item : this->GetTracker().GetItemDecks() | std::views::values)
      {
        const auto now = std::chrono::steady_clock::now();

        // Spawner availability is per-racer,
        // skip spawn if this racer is currently on pickup cooldown
        const auto cooldownIter = racer.deckCooldown.find(item.oid);
        if (cooldownIter != racer.deckCooldown.end() && now < cooldownIter->second)
          continue;

        processItemSpawn(
          clientId,
          racer,
          item.oid,
          item.currentItem,
          item.position);
      }

      for (const auto& eventItem : racer.eventItems)
        processItemSpawn(
          clientId,
          racer,
          eventItem.oid,
          eventItem.itemType,
          eventItem.position,
          3);
    }
  });

  // Flip first pass item spawn logic
  if (this->GetTracker().firstPassItemSpawn)
    this->GetTracker().firstPassItemSpawn = false;
}

void RaceInstance::TickObserverItemSpawners()
{
  if (_observers.empty())
    return;

  this->GetRoom([this](Room& room)
  {
    for (const data::Uid characterUid : _observers | std::views::keys)
    {
      // The client has nowhere to put the items until it loads into the race.
      if (_loadingObservers.contains(characterUid) || not room.HasPlayer(characterUid))
        continue;

      const ClientId clientId = room.GetPlayer(characterUid).GetClientId();
      auto& spawnedItemDecks = _observerItemDecks[characterUid];

      // Observers can watch any part of the course, so the distance does not matter.
      // Their client only hides items which are far away from its own horse, and they have none.
      for (const auto& itemDeck : _tracker.GetItemDecks() | std::views::values)
      {
        if (not spawnedItemDecks.insert(itemDeck.oid).second)
          continue;

        const protocol::AcCmdRCCreateItem spawn{
          .itemId = itemDeck.oid,
          .itemType = itemDeck.currentItem,
          .position = itemDeck.position,
          .spawnStyle = 0,
          .spawnerId = 0,
          .sizeLevel = 0};

        _raceNetworkHandler.GetCommandServer().QueueCommand<decltype(spawn)>(
          clientId,
          [spawn]()
          {
            return spawn;
          });
      }
    }
  });
}

void RaceInstance::TickMagicGauge()
{
  // Only regenerate magic during an active race (after the countdown finishes)
  const auto now = std::chrono::steady_clock::now();
  if (now <= this->GetRaceStartTimePoint())
    return;

  std::optional<ClientId> botControllerClientId;
  if (this->GetBotControllerUid() != data::InvalidUid)
    botControllerClientId = _raceNetworkHandler.FindClientIdByCharacterUid(
      this->GetBotControllerUid());

  this->GetRoom([this, &now, &botControllerClientId](Room& room)
  {
    const auto& regenerationInfo = _raceNetworkHandler.GetServerInstance().GetMagicRegistry().GetRegenInfo();
    const auto tickInterval = std::chrono::milliseconds(regenerationInfo.intervalMs);

    for (auto& [characterUid, racer] : this->GetTracker().GetRacers())
    {
      ClientId clientId{};
      if (racer.IsBot())
      {
        // Bots are simulated by the controller and leave the race with it.
        if (not botControllerClientId.has_value()
          || racer.state == tracker::RaceTracker::Racer::State::Disconnected)
        {
          continue;
        }

        clientId = *botControllerClientId;
      }
      else
      {
        if (not room.HasPlayer(characterUid))
          continue;

        clientId = room.GetPlayer(characterUid).GetClientId();
      }

      const bool isRacerHoldingItem = racer.magicItem.has_value();

      // Anchor at race start so fill time is consistent regardless of when the first pos-update arrives.
      if (racer.lastGaugeUpdateTimePoint == std::chrono::steady_clock::time_point::max())
        racer.lastGaugeUpdateTimePoint = this->GetRaceStartTimePoint();

      // Elapsed time since the last gauge update.
      const auto elapsed = now - racer.lastGaugeUpdateTimePoint;
      const auto elapsedTickCount = elapsed / tickInterval;

      if (elapsedTickCount > 0)
      {
        racer.lastGaugeUpdateTimePoint = now;

        // Set bonus (effect 3) lets the gauge keep filling while holding a spell.
        const bool canRegen = not isRacerHoldingItem
          or racer.activeSetEffect == registry::SetEquipEffect::GaugeWhileHolding;

        if (canRegen and racer.starPointValue < _gameModeInfo.starPointsMax)
        {
          const auto& setBonusInfo =
            _raceNetworkHandler.GetServerInstance().GetMagicRegistry().GetSetBonusInfo();

          uint32_t gainedPerTick = regenerationInfo.pointPerTick
            * (1000u + regenerationInfo.courageScaleBp * racer.mountStats.courage) / 1000u;

          // Set bonus (effect 2): passive gauge fills faster.
          if (racer.activeSetEffect == registry::SetEquipEffect::PassiveGaugeFaster)
            gainedPerTick = gainedPerTick * (10000u + setBonusInfo.passiveGaugeScaleBp) / 10000u;

          // BufGauge buff doubles regen while active.
          if (racer.effects[race::SkillEffect::BufGauge] or racer.effects[race::SkillEffect::BufGaugeCritical])
            gainedPerTick *= 2;

          // Set bonus (effect 3): while holding a spell, the gauge fills at a reduced rate.
          if (isRacerHoldingItem)
            gainedPerTick = gainedPerTick * setBonusInfo.holdingGaugeScaleBp / 10000u;

          const uint32_t totalGain = gainedPerTick * static_cast<uint32_t>(elapsedTickCount);
          racer.starPointValue = std::min(
            _gameModeInfo.starPointsMax,
            racer.starPointValue + totalGain);
        }
      }

      const bool shouldGiveItem =
        not isRacerHoldingItem and
        racer.starPointValue >= _gameModeInfo.starPointsMax;

      const protocol::AcCmdCRStarPointGetOK starPointResponse{
        .characterOid = racer.oid,
        .starPointValue = racer.starPointValue,
        .giveMagicItem = shouldGiveItem};

      _raceNetworkHandler.GetCommandServer().QueueCommand<decltype(starPointResponse)>(
        clientId,
        [starPointResponse]
        {
          return starPointResponse;
        });
    }
  });
}

void RaceInstance::PrepareGameMode()
{
  _gameModeId = static_cast<registry::GameModeId>(_parameters.gameMode);

  // If this is a mission, get the underlying gamemode and set it to the true gamemode
  // Room will contain the gamemode type as mission anyway
  if (_parameters.gameMode == protocol::GameMode::Mission)
  {
    const auto& mission = _raceNetworkHandler
      .GetServerInstance()
      .GetMissionRegistry()
      .GetMission(_parameters.missionId);

    if (not mission)
    {
      throw std::runtime_error(
        std::format("Mission with id {} not found in MissionRegistry", _parameters.missionId));
    }

    _gameModeId = static_cast<registry::GameModeId>(mission->gameMode);
  }

  _gameModeInfo = _raceNetworkHandler
    .GetServerInstance()
    .GetCourseRegistry()
    .GetCourseGameModeInfo(_gameModeId);
}

void RaceInstance::PickRandomMapFromCourse()
{
  uint32_t masterLevel{};
  // Use the room master's level to filter the maps
  _raceNetworkHandler.GetServerInstance()
    .GetDataDirector()
    .GetCharacter(_parameters.masterUid)
    .Immutable(
      [&masterLevel](const data::Character& character)
      {
        masterLevel = character.level();
      });

  // Filter out the maps that are above the master's level.
  std::vector<registry::MapBlockId> filtered;
  std::ranges::copy_if(
    std::as_const(_gameModeInfo.mapBlockPool),
    std::back_inserter(filtered),
    [this, masterLevel](registry::MapBlockId mapBlockId)
    {
      try
      {
        const auto& mapBlockInfo = _raceNetworkHandler.GetServerInstance()
          .GetCourseRegistry()
          .GetMapBlockInfo(
            mapBlockId);
        return mapBlockInfo.requiredLevel <= masterLevel;
      }
      catch (const std::exception& e)
      {
        spdlog::warn("Failed to get map block info for mapBlockId {}: {}", mapBlockId, e.what());
        return false;
      }
    });

  // Select a random map from the pool.
  std::uniform_int_distribution<registry::MapBlockId> distribution(
    0,
    static_cast<int>(filtered.size() - 1));

  _mapBlockId = filtered[distribution(server::util::GetRandomEngine())];
}

void RaceInstance::PrepareMap()
{
  if (_gameModeInfo.mapBlockPool.empty())
  {
    throw std::runtime_error(
      std::format(
        "Game mode {} does not have any maps",
        _gameModeId));
  }

  if (_parameters.mapBlockId == AllMapsCourseId && this->IsTraining())
  {
    _mapBlockId = 1;
  }
  // If the map is set to a course pick a random map.
  else if (_parameters.mapBlockId == AllMapsCourseId
    || _parameters.mapBlockId == NewMapsCourseId
    || _parameters.mapBlockId == HotMapsCourseId)
  {
    PickRandomMapFromCourse();
  }
  else
  {
    _mapBlockId = _parameters.mapBlockId;
  }

  _mapBlockInfo = _raceNetworkHandler
    .GetServerInstance()
    .GetCourseRegistry()
    .GetMapBlockInfo(_mapBlockId);

  try
  {
    // Prepare the item decks on the map.
    PrepareItemDecks();
  }
  catch (const std::exception& e)
  {
    throw std::runtime_error(
      std::format(
        "Exception while preparing items for game mode {} and map id {}: {}",
        _gameModeId,
        _mapBlockId,
        e.what()));
  }
}

void RaceInstance::PickRandomItemFromDeck(tracker::RaceTracker::ItemDeck& deck)
{
  if (deck.items.empty())
    return;

  std::uniform_int_distribution<size_t> distribution(0, deck.items.size() - 1);
  deck.currentItem = deck.items[distribution(server::util::GetRandomEngine())];
}

void RaceInstance::PrepareItemDecks()
{
  // Get the map position offset
  const auto& offset = _mapBlockInfo.offset;

  // Create item decks based on the game mode.
  for (const registry::DeckId usedDeckId : _gameModeInfo.usedDeckIds)
  {
    const auto& deckInfo = _raceNetworkHandler.GetServerInstance().GetCourseRegistry().GetDeckInfo(
      usedDeckId);

    for (const auto& deckInstance : _mapBlockInfo.itemDecks)
    {
      if (deckInstance.deckId != usedDeckId)
        continue;

      auto& deck = _tracker.AddItemDeck();
      deck.items = deckInfo.items;
      deck.respawnTime = deckInfo.respawnTime;

      // 50% chance for this item spawner to only spawn positional magic item 412
      if (_parameters.gameMode == protocol::GameMode::Magic)
      {
        std::bernoulli_distribution positionalSpawnerChance(0.5);
        if (positionalSpawnerChance(server::util::GetRandomEngine()))
        {
          static constexpr uint32_t positionalMagicItemDeckId = 412;
          deck.items = {positionalMagicItemDeckId};
        }
        else if (_parameters.teamMode != protocol::TeamMode::Team)
        {
          // Filter out team-only magic items
          const auto& courseRegistry = _raceNetworkHandler.GetServerInstance().GetCourseRegistry();
          const auto& magicRegistry = _raceNetworkHandler.GetServerInstance().GetMagicRegistry();

          std::erase_if(
            deck.items,
            [&](uint32_t deckItemId)
            {
              const auto magicSlot = courseRegistry.GetDeckItemInfo(deckItemId).magicSlot;
              const auto& slotInfo = magicRegistry.GetSlotInfo(magicSlot);
              return slotInfo.teamMode != 0;
            });
        }
      }
      
      deck.position = deckInstance.position + offset;

      PickRandomItemFromDeck(deck);
    }
  }
}

void RaceInstance::PrepareBots(uint8_t difficulty)
{
  _botControllerUid = data::InvalidUid;
  for (const auto& [characterUid, racer] : _tracker.GetRacers())
  {
    if (racer.IsBot())
      continue;

    if (racer.state != tracker::RaceTracker::Racer::State::Disconnected)
    {
      _botControllerUid = characterUid;
      break;
    }
  }

  // A race holds at most 8 racers, the humans plus the bots.
  static constexpr size_t MaxRacers = 8;

  static constexpr std::array<std::pair<uint32_t, uint32_t>, 4> DifficultyPresetIdRanges{{
    {8, 14},
    {15, 21},
    {22, 28},
    {219, 225},
  }};

  if (difficulty < 1 || difficulty > DifficultyPresetIdRanges.size())
    return;

  const auto& [firstPresetId, lastPresetId] = DifficultyPresetIdRanges[difficulty - 1];

  auto& aiRiderRegistry = _raceNetworkHandler.GetServerInstance().GetAiRiderRegistry();
  std::vector<registry::AiRiderPreset> botPresets;
  for (uint32_t presetId = firstPresetId; presetId <= lastPresetId; ++presetId)
    botPresets.push_back(aiRiderRegistry.GetPresetById(presetId));

  std::uniform_int_distribution<size_t> offsetDist(0, botPresets.size() - 1);
  std::ranges::rotate(
    botPresets,
    botPresets.begin() + static_cast<std::ptrdiff_t>(offsetDist(util::GetRandomEngine())));

  const auto humanCount = static_cast<size_t>(std::ranges::count_if(
    _tracker.GetRacers() | std::views::values,
    [](const tracker::RaceTracker::Racer& racer)
    {
      return not racer.IsBot();
    }));
  const size_t count = humanCount >= MaxRacers
    ? 0
    : std::min(botPresets.size(), MaxRacers - humanCount);

  std::string humanName;
  if (_botControllerUid != data::InvalidUid)
  {
    const auto characterRecord = _raceNetworkHandler.GetServerInstance().GetDataDirector().GetCharacter(
      _botControllerUid);
    if (characterRecord.IsAvailable())
    {
      characterRecord.Immutable([&humanName](const data::Character& character)
      {
        humanName = character.name();
      });
    }
  }

  static constexpr data::Uid BotUidBase = 0xF0000000u;

  for (size_t i = 0; i < count; ++i)
  {
    const auto& preset = botPresets[i];
    const data::Uid botUid = BotUidBase + preset.id;

    // Already tracked (bots were prepared and not torn down) - leave it alone.
    if (_tracker.IsRacer(botUid))
      continue;

    auto& racer = _tracker.AddRacer(botUid);
    racer.state = tracker::RaceTracker::Racer::State::Loading;
    racer.team = tracker::RaceTracker::Racer::Team::Solo;
    racer.botConfig = tracker::RaceTracker::Racer::BotConfig{
      .presetId = preset.id,
      .aiDifficulty = difficulty,
      .aiType = preset.aiType,
      .name = preset.name == humanName
        ? std::format("({})", preset.name)
        : preset.name};

    _raceNetworkHandler.ApplyMountEquipmentStats(racer, preset.equipmentTids);
  }
}

bool RaceInstance::IsTraining() const
{
  // Check if race is a single speed/magic race
  const auto& parameters = this->GetParameters();
  const protocol::GameMode gameMode = parameters.gameMode;
  const protocol::TeamMode teamMode = parameters.teamMode;

  return
    teamMode == protocol::TeamMode::Single and
    (gameMode == protocol::GameMode::Speed or gameMode == protocol::GameMode::Magic);
}

} // namespace server
