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

#ifndef RACETRACKER_HPP
#define RACETRACKER_HPP

#include "server/tracker/Tracker.hpp"

#include <libserver/data/DataDefinitions.hpp>
#include <libserver/network/command/proto/CommonStructureDefinitions.hpp>
#include <libserver/registry/ItemRegistry.hpp>

#include <array>
#include <chrono>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace server::tracker
{

//! Invalid course time represents a did not finish state in the client scoreboard.
constexpr uint32_t InvalidCourseTime = std::numeric_limits<uint32_t>::max();

constexpr std::chrono::milliseconds EventThrottleDuration{250};

//! A race tracker.
class RaceTracker
{
public:
  //! A per-racer event item (e.g. egg) visible only to one racer.
  struct EventItem
  {
    Oid oid{};
    uint32_t itemType{};
    protocol::Vector3 position{};
  };

  //! A racer.
  struct Racer
  {
    enum class State
    {
      Disconnected,
      Loading,
      Racing,
      Finishing,
    };

    using Team = protocol::TeamColor;

    struct ItemInstance
    {
      std::chrono::steady_clock::time_point expiryTimePoint;
    };

    Oid oid{InvalidEntityOid};
    State state{State::Disconnected};
    Team team{Team::Solo};
    //! The racer's position in the world, as a vector.
    protocol::Vector3 worldPosition{};
    uint32_t starPointValue{};
    uint32_t jumpComboValue{};
    uint32_t courseTime{InvalidCourseTime};
    std::optional<uint32_t> magicItem{};
    uint32_t magicItemGeneration{};
    //! The racer's progress on the race track.
    //! Normalised by the client to: 0.0f <= x <= 1.0f
    float raceProgress{};

    //! A set of tracked items in racer's proximity.
    std::unordered_set<Oid> trackedDecks;
    //! A deck cooldown time point tracker.
    std::unordered_map<Oid, std::chrono::steady_clock::time_point> deckCooldown;

    //! Per-racer event items (e.g. eggs) visible only to this racer.
    std::vector<EventItem> eventItems;

    //! Active skill effects indexed by skillEffectId (0-23).
    static constexpr size_t EffectCount = 24;
    std::array<bool, EffectCount> effects{};
    //! Per-effect generation counter, incremented on each apply, used to invalidate stale removal timers.
    std::array<uint32_t, EffectCount> effectGenerations{};
    //! When each effect was last applied.
    std::array<std::chrono::steady_clock::time_point, EffectCount> effectAppliedAt{};

    //! Rank of the currently active removeMagic attack (0 = none active).
    uint32_t attackRank{};
    std::chrono::steady_clock::time_point dragonReceivedAt{};

    //! Anchor for time-based magic gauge regen. Default-constructed = uninitialized,
    //! lazily set to raceStartTimePoint on the first regen tick.
    std::chrono::steady_clock::time_point lastGaugeUpdateTimePoint{
      std::chrono::steady_clock::time_point::max()};

    //! Snapshot of the racer's mount stats taken at race start, used by per-tick
    //! magic-mode calculations to avoid a DataDirector lookup on every pos-update.
    struct MountStatsSnapshot
    {
      uint32_t agility{};
      uint32_t ambition{};
      uint32_t rush{};
      uint32_t endurance{};
      uint32_t courage{};
    };
    MountStatsSnapshot mountStats{};

    struct PotentialSnapshot
    {
      uint32_t type{};
      uint32_t value{};
    };
    PotentialSnapshot potential{};

    registry::SetEquipEffect activeSetEffect{registry::SetEquipEffect::None};

    struct MagicTargetInfo
    {
      uint16_t casterOid;
      uint16_t effectInstanceId;
      bool started{false};
    };
    std::optional<MagicTargetInfo> pendingMagicTarget{};

    struct BotConfig
    {
      uint32_t presetId{};
      uint32_t aiDifficulty{};
      uint32_t aiType{};
      std::string name{};
    };
    std::optional<BotConfig> botConfig{};

    [[nodiscard]] bool IsBot() const noexcept { return botConfig.has_value(); }
  };

  //! An item deck.
  struct ItemDeck
  {
    //! An object identifier.
    Oid oid{};
    //! A list of items spawnable in this item deck.
    std::vector<uint32_t> items{};
    //!
    uint32_t currentItem{};
    //! A respawn time for the items in the deck.
    std::chrono::milliseconds respawnTime{};
    //! A time point of the next respawn.
    std::chrono::steady_clock::time_point respawnTimePoint{
      std::chrono::steady_clock::time_point::min()};
    protocol::Vector3 position{};
  };

  //! An event
  struct Event
  {
    uint32_t id{};
    std::chrono::steady_clock::time_point throttledUntil{};
  };

  struct TeamInfo
  {
    float points{0.0f};
    uint32_t boostCount{0};
    bool gaugeLocked{false};
    std::chrono::steady_clock::time_point lastBoostTimePoint{
      std::chrono::steady_clock::time_point::min()};
  };

  TeamInfo blueTeam{};
  TeamInfo redTeam{};

  //! A flag to indicate whether all items should be spawned.
  bool firstPassItemSpawn{true};

  //! An object map.
  using RacerObjectMap = std::map<data::Uid, Racer>;
  //! A deck item object map.
  using ItemDeckMap = std::map<Oid, ItemDeck>;
  //! An event map.
  using EventMap = std::unordered_map<uint32_t, Event>;

  //! Adds a racer for tracking.
  //! @param characterUid Character UID.
  //! @returns A reference to the racer record.
  Racer& AddRacer(data::Uid characterUid);
  //! Removes a racer from tracking.
  //! @param characterUid Character UID.
  void RemoveRacer(data::Uid characterUid);
  //! Returns whether the character is a racer.
  //! @param characterUid Character UID.
  //! @return `true` if the character is a racer,
  //!          otherwise returns `false`;
  bool IsRacer(data::Uid characterUid) const;
  //! Returns reference to the racer record.
  //! @returns Racer record.
  [[nodiscard]] Racer& GetRacer(data::Uid characterUid);
  //! Returns reference to the racer record by OID.
  //! @throws std::runtime_error if no racer with the given OID is tracked.
  [[nodiscard]] Racer& GetRacerByOid(Oid oid);
  //! Returns whether a racer with the given OID is tracked.
  [[nodiscard]] bool HasRacerWithOid(Oid oid) const;
  //! Returns the character UID of the racer with the given OID.
  //! @throws std::runtime_error if no racer with the given OID is tracked.
  [[nodiscard]] data::Uid GetCharacterUidByOid(Oid oid) const;
  //! Returns a reference to all racer records.
  //! @return Reference to racer records.
  [[nodiscard]] RacerObjectMap& GetRacers();

  //! Adds an item for tracking.
  //! @returns A reference to the new item record.
  ItemDeck& AddItemDeck();
  //! Removes an item from tracking.
  //! @param itemId Item OID.
  void RemoveItemDeck(Oid itemId);
  //! Returns reference to the item record.
  //! @param itemId Item OID.
  //! @returns Item record.
  [[nodiscard]] ItemDeck& GetItemDeck(Oid itemId);
  //! Returns a reference to all item records.
  //! @return Reference to item records.
  [[nodiscard]] ItemDeckMap& GetItemDecks();

  //! Returns a reference to all of the event records.
  //! @return Reference to event records.
  [[nodiscard]] EventMap& GetEvents();
  //! Checks and throttles an event.
  //! @param eventId Event ID.
  //! @returns True if event exists and is throttled, else event is tracked.
  bool IsEventThrottled(uint32_t eventId);

  //! Adds a per-racer event item for the given character.
  //! @returns Reference to the new event item record.
  EventItem& AddEventItem(data::Uid characterUid);
  //! Finds a per-racer event item by OID.
  //! @returns The OID if found, otherwise InvalidEntityOid.
  Oid FindEventItem(data::Uid characterUid, Oid oid);
  //! Returns reference to a per-racer event item by OID.
  //! @throws std::runtime_error if not found.
  [[nodiscard]] EventItem& GetEventItem(data::Uid characterUid, Oid oid);
  //! Removes a per-racer event item by OID.
  void RemoveEventItem(data::Uid characterUid, Oid oid);

  //! Returns the next object instance ID and increments the internal counter.
  //! @param increment The value to increment the internal counter by.
  //! @returns The next object instance ID before incrementing.
  uint16_t GetNextEffectInstanceIdAndIncrementBy(uint16_t increment);

  //! Records where an ice wall icicle was placed, keyed by its effect instance ID.
  void AddIceWallObstacle(uint16_t effectInstanceId, const protocol::Vector3& position);
  //! Returns the position of an ice wall icicle, or nullptr if it is not tracked.
  [[nodiscard]] const protocol::Vector3* FindIceWallObstacle(uint16_t effectInstanceId) const;
  //! Stops tracking an ice wall icicle.
  void RemoveIceWallObstacle(uint16_t effectInstanceId);

  void Clear();

private:
  //! Mapping between character UIDs and their assigned OIDs.
  //! It's important these persist across races in a room as the client does not clear assignments internally. 
  std::unordered_map<data::Uid, Oid> _characterOids;
  //! Next OID for new character entities (100+).
  Oid _nextCharacterOid = 100;
  //! Next OID for item entities (1–99, reset each race).
  Oid _nextItemDeckOid = 1;
  //! Racer entities.
  RacerObjectMap _racers;
  //! Item deck entities.
  ItemDeckMap _itemDecks;
  //! Tracked race map events.
  EventMap _events;
  //! Next effect instance ID.
  uint16_t _nextEffectInstanceId = 0;
  //! Position of every live ice wall icicle, keyed by effect instance ID.
  std::unordered_map<uint16_t, protocol::Vector3> _iceWallObstacles;
};

} // namespace server::tracker

#endif // RACETRACKER_HPP
