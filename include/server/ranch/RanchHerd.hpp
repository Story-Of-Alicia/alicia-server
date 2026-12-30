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

#ifndef RANCHHERD_HPP
#define RANCHHERD_HPP

#include "server/ranch/RanchGround.hpp"
#include "server/ranch/RanchHorseTraits.hpp"
#include "server/tracker/RanchTracker.hpp"

#include <libserver/network/command/proto/CommonMessageDefinitions.hpp>
#include <libserver/network/command/proto/RanchMessageDefinitions.hpp>
#include <libserver/network/NetworkDefinitions.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <unordered_map>
#include <variant>
#include <vector>

namespace server
{

//! Brings the horses which idle on a ranch to life.
//!
//! The behaviour and its numbers come from the scripts of the original server:
//! `ai_ranch_horse.lua`, `ai_ranch_foal.lua` and `intro_start_server.lua`.
//!
//! The server only tells the clients where a horse goes. The client walks the horse there,
//! and picks the gait which matches the speed.
//!
//! The herd can be used from multiple threads.
class RanchHerd final
{
public:
  using ClientId = network::ClientId;
  using Clock = std::chrono::steady_clock;
  //! A command to send to the clients on the ranch.
  using Command = std::variant<
    protocol::AcCmdRCMobResetPos,
    protocol::AcCmdRCMobSetVelocity,
    protocol::AcCmdRCMobMove,
    protocol::AcCmdRCMobStop,
    protocol::AcCmdRCMobLookAt,
    protocol::AcCmdRCMobSetState,
    protocol::AcCmdRCMobGazeAt,
    protocol::AcCmdRCMissionEvent,
    protocol::AcCmdRCMobDead,
    protocol::AcCmdRCMobAddMob>;
  //! A function which sends a command to a client.
  using SendFunction = std::function<void(ClientId, const Command&)>;
  using TraitsMap = std::map<data::Uid, RanchHorseTraits>;

  //! What a client told about its character.
  struct PlayerUpdate
  {
    tracker::Oid oid{tracker::InvalidEntityOid};
    //! Whether the ranch belongs to the character.
    bool isOwner{false};
    RanchGround::Point position{};
    //! State of the character, as sent in a snapshot.
    uint64_t state{};
  };

  RanchHerd();

  //! Adds a client which is entering the ranch.
  void AddClient(ClientId clientId);
  //! Removes a client from the ranch.
  void RemoveClient(ClientId clientId);
  //! Updates the character of a client. The first update also means that the client loaded the ranch,
  //! as it ignores commands for horses which it did not load yet.
  void UpdatePlayer(ClientId clientId, const PlayerUpdate& update, Clock::time_point now);

  //! Sets what the behaviour of the horses depends on.
  void SetHorseTraits(TraitsMap traits);

  //! Places the horse again on all clients, after they were told to create it anew.
  void RespawnHorse(data::Uid horseUid);
  //! Replaces a horse with another one, which continues from its place.
  void ReplaceHorse(data::Uid horseUid, data::Uid newHorseUid);
  //! Lets the horse leave the ranch through the portal. It does not have to be tracked anymore.
  //! The clients are told to remove the horse once it is gone.
  //! @returns Whether the horse is leaving. If not, it has to be removed by the caller.
  bool ReleaseHorse(data::Uid horseUid);
  //! Calls a horse to the character of the client. Only the owner of the ranch can do that.
  void CallHorse(ClientId clientId, tracker::Oid horseOid);

  //! Advances the herd to the current time.
  //! Can be called as often as convenient, the herd limits its rate on its own.
  //! @param trackedHorses Horses tracked on the ranch.
  //! @param now The current time.
  //! @param send Function to send the commands with.
  void Tick(
    const tracker::RanchTracker::ObjectMap& trackedHorses,
    Clock::time_point now,
    const SendFunction& send);

private:
  using Point = RanchGround::Point;
  using MissionEvent = protocol::AcCmdRCMissionEvent::MissionEvent;
  //! Seconds for which the herd has been observed.
  //! Stands still while there is nobody on the ranch.
  using Time = double;

  //! What the horse is up to. The states of the original script.
  enum class Activity
  {
    //! Stands after it appeared.
    Spawned,
    //! Lives its own life.
    Free,
    //! Runs away from a player.
    Fleeing,
    //! Answers the call of a player.
    Called,
    //! Leaves the ranch for good.
    Leaving
  };

  //! Progress of answering a call.
  enum class CallStep
  {
    //! Decides whether to ignore the caller.
    Answer,
    Look,
    //! Only looks at the caller.
    Gaze,
    Accept,
    FindPath,
    Approach,
    //! Stands with the caller.
    Greet
  };

  //! Progress of leaving the ranch.
  enum class LeaveStep
  {
    //! Goes to the portal.
    Walk,
    //! Looks at the owner for the last time.
    Farewell,
    Vanish,
    //! The horse is not on the ranch anymore.
    Gone
  };

  struct Call
  {
    tracker::Oid callerOid{tracker::InvalidEntityOid};
    CallStep step{CallStep::Answer};
    uint32_t pathCount{0};
    //! When the current step ends.
    Time stepEndTime{};
    //! When to stop following the caller, once the horse came to them.
    std::optional<Time> followEndTime;
  };

  //! A run to a place, together with other horses.
  struct GroupMove
  {
    Point target{};
    //! How far from the target the horse can end up.
    float spread{};
    float speed{};
    //! Whether to slow down close to the target.
    bool slowsDown{false};
  };

  struct Horse
  {
    tracker::Oid oid{tracker::InvalidEntityOid};
    RanchHorseTraits traits;
    MountGroupAction groupAction{MountGroupAction::Normal};

    Activity activity{Activity::Spawned};
    //! When to continue with the activity. The horse walks regardless.
    Time activeTime{};

    Point position{};
    //! Point around which the horse wanders.
    Point pivot{};
    //! Unit vector of the direction the horse is facing.
    Point direction{.x = 1.0f, .z = 0.0f};
    //! Points left to walk to. Empty when the horse is standing.
    std::vector<Point> path;
    float speed{};
    //! The speed which the clients know.
    float sentSpeed{};

    //! When to place the horse on the clients.
    std::optional<Time> spawnTime;
    //! Whether the horse still has to decide what to do after it arrived.
    bool hasArrived{true};
    //! Whether the horse moves only to get out of the way.
    bool isMakingWay{false};
    //! Whether the horse has rested since it was added to the herd.
    bool hasRested{false};
    //! When to move next.
    Time moveTime{};
    //! When to check the distance to the leader next.
    Time followTime{};
    //! When to possibly approach the owner next.
    Time friendlyTime{};

    //! What the horse is looking at.
    tracker::Oid gazeOid{tracker::InvalidEntityOid};
    Time gazeEndTime{};
    //! When to show that the horse is displeased.
    std::optional<Time> displeasedTime;
    //! When to return to the idle state after another state was played.
    std::optional<Time> idleStateTime;
    //! When to run away from a player.
    std::optional<Time> fleeTime;

    //! Bites left to take while grazing.
    uint32_t biteCount{0};
    //! When to take the next bite.
    Time biteTime{};
    //! Whether the horse has its head down in the grass.
    bool isEating{false};

    //! How annoyed the horse is by calls.
    float anger{0.0f};
    Time angerResetTime{};
    Call call;
    LeaveStep leaveStep{LeaveStep::Walk};

    std::optional<GroupMove> groupMove;
    //! Whether the horse runs somewhere with the group, and will slow down there.
    bool isGroupMoving{false};
    bool slowsDown{false};
    //! Whether the horse leads the parade.
    bool isParadeLeader{false};
    //! Index of the next point on the way around the ranch.
    size_t routeIndex{0};
    //! The other horse of the pair.
    data::Uid pairUid{data::InvalidUid};
  };

  struct Client
  {
    //! When to place the horses on the client next. Empty once that has been done.
    std::optional<Time> placementTime;
    //! When the client is considered loaded, even if it did not report itself.
    Time loadTimeout{};
    bool isLoading{true};
    //! How many times the horses were placed since the client loaded.
    size_t placementCount{0};
  };

  struct Player
  {
    tracker::Oid oid{tracker::InvalidEntityOid};
    bool isOwner{false};
    Point position{};
    //! Unit vector of the direction the player last moved in.
    Point direction{.x = 1.0f, .z = 0.0f};
    //! Whether the player jumps or rears up.
    bool isLeaping{false};
    float speed{0.0f};
    //! Position from which the speed is measured, and when the player was there.
    Point measuredPosition{};
    Clock::time_point measuredTime{};
    Clock::time_point updateTime{};
  };

  //! Advances the horses by a short step.
  void Step(float elapsedSeconds);

  //! Synchronizes the horses with those tracked on the ranch.
  void UpdateHorses(const tracker::RanchTracker::ObjectMap& trackedHorses);
  void UpdatePairs();
  [[nodiscard]] Horse CreateHorse(tracker::Oid oid, const RanchHorseTraits& traits);
  //! Sends the horse to the place of its new group action.
  void ChangeGroupAction(data::Uid horseUid, Horse& horse);

  void TickHorse(data::Uid horseUid, Horse& horse, float elapsedSeconds);
  void Walk(Horse& horse, float elapsedSeconds);

  void TickSpawned(Horse& horse);
  void TickFree(data::Uid horseUid, Horse& horse);
  void TickFleeing(Horse& horse);
  void TickCalled(data::Uid horseUid, Horse& horse);
  void TickLeaving(Horse& horse);

  void BecomeFree(Horse& horse);
  void Graze(Horse& horse);
  //! Decides what to do after arriving.
  void Rest(data::Uid horseUid, Horse& horse);
  //! Decides where to go next.
  void StartWalking(data::Uid horseUid, Horse& horse);
  //! Reacts to what is in the way.
  void WatchPath(data::Uid horseUid, Horse& horse);

  //! Possibly pays attention to the owner instead of going anywhere.
  //! @returns Whether the horse did so.
  bool TryNoticeOwner(Horse& horse);
  //! Leads the herd, or follows the leader.
  //! @returns Whether the horse did so.
  bool TryFollowLeader(data::Uid horseUid, Horse& horse);
  void LeadBusyHerd(data::Uid horseUid, Horse& horse);
  void LeadParade(data::Uid horseUid, Horse& horse);
  //! Makes the other horses of the group action run to the same place.
  void NotifyHerd(data::Uid horseUid, const Horse& horse, const GroupMove& groupMove);
  void StartGroupMove(Horse& horse);

  void Flee(Horse& horse);

  void StartCall(Horse& horse, tracker::Oid callerOid);
  void AnswerCall(data::Uid horseUid, Horse& horse);
  void LookAtCaller(Horse& horse, const Player& caller);
  void FindPathToCaller(Horse& horse, const Player& caller);
  void ApproachCaller(Horse& horse, const Player& caller);
  void EndCall(Horse& horse);

  //! Makes the horse walk along the path.
  void StartPath(Horse& horse, std::vector<Point> path);
  void StopWalking(Horse& horse);
  void SetSpeed(Horse& horse, float speed);
  void SetState(Horse& horse, uint32_t state);
  //! Plays a state for some time.
  void PlayState(Horse& horse, uint32_t state, double duration);
  void LookAt(Horse& horse, Point point);
  void StartGaze(Horse& horse, tracker::Oid targetOid, double duration);
  void StopGaze(Horse& horse);
  void SendMove(Horse& horse);
  void SendEvent(MissionEvent event, uint32_t value1, uint32_t value2);

  [[nodiscard]] static float GetDefaultSpeed(const Horse& horse);
  //! Returns the distance which is left to walk.
  [[nodiscard]] static float GetRemainingDistance(const Horse& horse);
  //! Returns whether the horse may choose to go to the point.
  [[nodiscard]] static bool IsAllowed(const Horse& horse, Point point);

  //! Returns the horse with the highest level in the same group action, or null.
  [[nodiscard]] const std::pair<const data::Uid, Horse>* FindLeader(const Horse& horse) const;
  //! Returns the nearest other horse within the distance, or null. Ignores the other horse of the pair.
  [[nodiscard]] const std::pair<const data::Uid, Horse>* FindNearbyHorse(
    data::Uid horseUid,
    const Horse& horse,
    Point point,
    float distance) const;
  //! Returns whether another horse stands on the point or is on the way to it.
  [[nodiscard]] bool IsOccupied(
    data::Uid horseUid,
    data::Uid pairUid,
    Point point,
    float distance) const;

  [[nodiscard]] const Player* FindNearestPlayer(Point point) const;
  [[nodiscard]] const Player* FindPlayer(tracker::Oid oid) const;
  [[nodiscard]] const Player* FindOwner() const;
  //! Returns whether the player scares the horses.
  [[nodiscard]] bool IsThreatening(const Player& player) const;

  //! Returns the commands which put the horse in its current state on a client.
  [[nodiscard]] static std::vector<Command> GetPlacementCommands(const Horse& horse);

  //! Returns a random walkable point around the point, or nothing if none was found.
  [[nodiscard]] std::optional<Point> RollPoint(const Horse& horse, Point center, float spread);
  [[nodiscard]] float RollFloat(float min, float max);
  [[nodiscard]] bool RollChance(float chance);

  std::mutex _mutex;
  Clock::time_point _lastTickTime{};
  Time _time{0.0};
  std::map<data::Uid, Horse> _horses;
  TraitsMap _traits;
  std::unordered_map<ClientId, Client> _clients;
  std::unordered_map<ClientId, Player> _players;
  //! Commands to send at the end of the next tick.
  std::vector<Command> _commands;
  std::mt19937 _randomEngine;
};

} // namespace server

#endif // RANCHHERD_HPP
