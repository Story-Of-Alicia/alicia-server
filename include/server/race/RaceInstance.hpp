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

#ifndef RACEINSTANCE_HPP
#define RACEINSTANCE_HPP

#include "server/tracker/RaceTracker.hpp"

#include <libserver/data/DataDefinitions.hpp>
#include <libserver/network/NetworkDefinitions.hpp>
#include <libserver/network/command/proto/CommonStructureDefinitions.hpp>
#include <libserver/registry/CourseRegistry.hpp>

#include <chrono>
#include <functional>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace server
{

class RaceNetworkHandler;
class Room;

class RaceInstance
{
public:
  using Clock = std::chrono::steady_clock;
  
  enum class Stage
  {
    Waiting,
    Loading,
    Racing,
    Finishing,
  };

  struct Parameters
  {
    //! High-level room category (Speed = 1, Magic = 2, Mission = 6).
    protocol::GameMode gameMode{};
    //! A team mode of the race.
    protocol::TeamMode teamMode{};
    //! A map block ID of the race.
    registry::MapBlockId mapBlockId{};
    //! A mission ID of the race.
    uint16_t missionId{};
    //! A UID of the master.
    data::Uid masterUid{};
  };

  explicit RaceInstance(
    RaceNetworkHandler& raceDirector,
    uint32_t roomUid);
  ~RaceInstance() = default;

  void GetRoom(const std::function<void(Room&)>& consumer);
  void GetRoom(const std::function<void(const Room&)>& consumer) const;

  bool Start(const Parameters& parameters);
  void Stop();

  void Tick();

  uint32_t GetRoomUid();

  const Parameters& GetParameters() const;
  Parameters& GetParameters();

  //! Gets the resolved underlying gameplay rule set (Speed = 1, Magic = 2) for items and track mechanics.
  [[nodiscard]] registry::GameModeId GetGameModeId() const;
  [[nodiscard]] registry::MapBlockId GetMapBlockId() const;

  [[nodiscard]] Clock::time_point GetLoadingStartTimePoint() const noexcept;
  [[nodiscard]] Clock::time_point GetRaceStartTimePoint() const noexcept;

  [[nodiscard]] uint64_t ToRaceClock(Clock::time_point timePoint) const noexcept;

  [[nodiscard]] Stage GetStage() const noexcept;
  [[nodiscard]] Clock::time_point GetStageTimeoutTimePoint() const noexcept;

  [[nodiscard]] tracker::RaceTracker& GetTracker();
  [[nodiscard]] const tracker::RaceTracker& GetTracker() const;

  [[nodiscard]] protocol::BonusCourseType GetBonusCourseType() const noexcept;
  void SetBonusCourseType(protocol::BonusCourseType type) noexcept;

  [[nodiscard]] data::Uid GetBotControllerUid() const noexcept;

  //! Sets the characters observing the race, and reserves their OIDs.
  void SetObservers(const std::unordered_set<data::Uid>& observers);
  //! Characters observing the race and their OIDs.
  //! Does not include observers which entered the room during the race.
  [[nodiscard]] const std::unordered_map<data::Uid, tracker::Oid>& GetObservers() const noexcept;
  void RemoveObserver(data::Uid characterUid);
  //! Marks that the observer has loaded into the race.
  void SetObserverLoaded(data::Uid characterUid);
  //! Spawns the item deck for the observers again, after a racer has picked it up.
  void RespawnItemDeckForObservers(tracker::Oid itemDeckOid);

  struct PendingDifficultyAdvance
  {
    uint8_t nextDifficulty{};
    uint16_t mapBlockId{};
  };
  //! Returns and clears the pending difficulty advance, if any.
  [[nodiscard]] std::optional<PendingDifficultyAdvance> TakePendingDifficultyAdvance() noexcept;

private:
  void TickLoading();
  void TickRacing();
  void TickFinishing();

  void TickActiveRaceContent();
  void TickItemSpawners();
  void TickObserverItemSpawners();
  void TickMagicGauge();

  void PrepareGameMode();
  void PickRandomMapFromCourse();
  void PrepareMap();

public:
  // todo: this needs to be fixed
  void PickRandomItemFromDeck(tracker::RaceTracker::ItemDeck& deck);
  void PrepareBots(uint8_t difficulty);
  bool IsTraining() const;

private:
  void PrepareItemDecks();

  const uint32_t _roomUid{};

  //! The race parameters.
  Parameters _parameters;

  registry::GameModeId _gameModeId{};
  registry::Course::GameModeInfo _gameModeInfo;
  registry::MapBlockId _mapBlockId{};
  registry::Course::MapBlockInfo _mapBlockInfo;
  
  //! A time point of when the race started loading.
  Clock::time_point _loadingStartTimePoint{
    Clock::time_point::max()};
  //! A time point of when the race started.
  Clock::time_point _raceStartTimePoint{
    Clock::time_point::max()};

  //! The current stage of the race.
  Stage _stage{Stage::Waiting};
  //! A time point of when the stage timeout occurs.
  Clock::time_point _stageTimeoutTimePoint{
    Clock::time_point::max()};

  //! A race object tracker.
  tracker::RaceTracker _tracker;

  protocol::BonusCourseType _bonusCourseType{
    protocol::BonusCourseType::None};

  data::Uid _botControllerUid{data::InvalidUid};

  std::unordered_map<data::Uid, tracker::Oid> _observers;
  //! Observers which are still loading into the race.
  std::unordered_set<data::Uid> _loadingObservers;
  //! Item decks which are already spawned for the observers.
  std::unordered_map<data::Uid, std::unordered_set<tracker::Oid>> _observerItemDecks;

  std::optional<PendingDifficultyAdvance> _pendingDifficultyAdvance{};

  RaceNetworkHandler& _raceNetworkHandler;
};

} // namespace server

#endif // RACEINSTANCE_HPP
