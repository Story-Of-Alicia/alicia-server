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

#include "server/ranch/RanchHerd.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>
#include <utility>

namespace server
{

namespace
{

//! Seconds between the ticks, at the least.
constexpr float TickInterval = 0.05f;
//! Seconds by which a single tick can advance the herd.
//! The herd stands still while there is nobody on the ranch.
constexpr float MaxTickTime = 1.5f;
//! Seconds by which the horses are advanced at once.
constexpr float StepTime = 0.1f;

//! How far in front of a horse is the point which it is told to look at when it is placed.
constexpr float LookDistance = 10.0f;

//! Seconds after which the client is considered loaded, in case it did not report itself.
constexpr double ClientLoadTimeout = 15.0;
//! Seconds the client gets to create a horse before it is placed.
constexpr double SpawnDelay = 1.0;
//! The client does not tell when it created a horse, and ignores the commands until then.
//! So the horses are placed over and over while the client loads...
constexpr double LoadingPlacementInterval = 0.9;
//! ...and a few more times once it has loaded. These are the seconds between them.
constexpr std::array PlacementIntervals{0.3, 0.7, 1.0, 2.0, 2.0};

// Speeds are in units per second.

constexpr float DefaultSpeed = 1.4f;
constexpr float FoalSpeed = 4.0f;
//! An injured horse never goes faster than this.
constexpr float InjuredSpeed = 5.0f / 3.6f;
constexpr float BusyBonusSpeed = 2.0f;
constexpr float ExcitedBonusSpeed = 2.0f;
constexpr float ParadeBonusSpeed = 5.0f;
//! Speed of the way to the place of a new group action. The original server did not have it,
//! as the horses only changed places when the ranch was opened again.
constexpr float RelocationSpeed = 4.0f;

//! How close to a turn of the path the horse heads to the next point.
//! The client stops the horse for a moment if it reaches the point first.
constexpr float TurnDistance = 0.3f;
//! How many seconds before a turn the horse heads to the next point, for the higher speeds.
constexpr float TurnTime = 0.15f;
//! Seconds by which the clients can be behind the server.
constexpr float ClientDelay = 0.15f;

constexpr float SpawnRestMin = 5.0f;
constexpr float SpawnRestMax = 6.5f;
//! Additional rest of a foal.
constexpr float FoalSpawnRestMin = 9.0f;
constexpr float FoalSpawnRestMax = 10.0f;
constexpr float FirstRestMin = 5.0f;
constexpr float FirstRestMax = 25.0f;
constexpr float RestMin = 35.0f;
constexpr float RestMax = 55.0f;
constexpr float FoalRestMin = 40.0f;
constexpr float BusyRestRatio = 0.3f;

//! Horses standing closer to each other than this move away.
constexpr float CrowdedDistance = 4.0f;
//! The same distance for horses which like to be alone.
constexpr float IndividualDistance = 12.0f;
constexpr double CrowdedRest = 0.2;
//! Horses move out of the way of players who are this close.
constexpr float PlayerTooCloseDistance = 2.0f;

constexpr float GrazeChance = 0.3f;
constexpr float GreedyGrazeRatio = 3.0f;
constexpr float BusyGrazeRatio = 0.5f;
constexpr float BiteCountMin = 3.0f;
constexpr float BiteCountMax = 5.0f;
//! Seconds reserved for each bite.
constexpr float BiteDuration = 5.0f;

constexpr float GazeChance = 0.5f;
constexpr float GazeAtPlayerChance = 0.4f;
constexpr float GazeAtPlayerDistance = 15.0f;
constexpr float GazeAtPlayerMaxDistance = GazeAtPlayerDistance + 5.0f;
constexpr float GazeAtHorseDistance = 10.0f;

constexpr float BadFeelingDispleasedChance = 0.25f;
constexpr float VeryBadFeelingDispleasedChance = 0.5f;

//! Seconds between the checks of the distance to the leader.
constexpr double FollowInterval = 10.0;
constexpr float FollowDistance = 12.0f;
constexpr float FollowSpread = 10.0f;
constexpr float FoalFollowMaxDistance = 50.0f;

//! How the horse occasionally pays attention to the owner.
constexpr float FriendlyIntervalMin = 10.0f;
constexpr float FriendlyIntervalMax = 20.0f;
constexpr float FriendlyChance = 0.1f;
constexpr float FriendlyApproachChance = 0.2f;

constexpr float ForwardDistanceMin = 5.0f;
constexpr float ForwardDistanceMax = 20.0f;
constexpr float SideDistanceMin = 5.0f;
constexpr float SideDistanceMax = 15.0f;
constexpr float FoalDistanceMin = 2.0f;
constexpr float FoalDistanceMax = 5.0f;
constexpr float WanderSpread = 10.0f;
constexpr float GloomySpread = 2.0f;
constexpr float PairingSpread = 3.0f;
constexpr float PairFollowSpread = 2.0f;
//! How many times longer than the straight line a path may be,
//! so that the horses do not wander to the other side of a building.
constexpr float MaxDetour = 1.3f;
//! Horses further from their pivot than this return to it even with a detour.
constexpr float AwayDistance = 30.0f;
//! Attempts to find a free point.
constexpr uint32_t AttemptCount = 10;
//! Seconds to wait after not finding one.
constexpr double RetryDelay = 3.0;

//! How far ahead and how much to the sides (cosine of 40 degrees) a horse looks for others in its way.
constexpr float WatchDistance = 5.0f;
constexpr float WatchCosine = 0.766f;
constexpr float CollisionDistance = 2.0f;

//! How far from the leader the other horses join a group move.
constexpr float GroupMoveRange = 50.0f;
constexpr float BusyMoveChance = 0.75f;
constexpr float BusyMoveSpeed = 13.0f;
constexpr float BusyMoveSpread = 5.0f;
constexpr float BusySlowDistance = 5.0f;
constexpr float BusySlowSpeed = 7.0f;
constexpr float ParadeSpread = 2.0f;
constexpr float ParadeNextDistance = 3.0f;

//! Players scare horses closer than this when they gallop, jump or rear up.
constexpr float FleeDistance = 9.0f;
constexpr float ThreateningSpeed = 50.0f / 3.6f;
constexpr float FleeDelayMax = 0.3f;
constexpr float FleeDelayMin = 0.05f;
constexpr float FleeLengthMin = 10.0f;
constexpr float FleeLengthMax = 12.0f;
constexpr float FleeSpread = 2.0f;
constexpr float FleeSpeed = 15.0f;
constexpr float FleeSlowDistance = 4.0f;
constexpr float FleeSlowSpeed = 7.0f;
constexpr float FleeMaxDetour = 2.0f;

constexpr float CallDistance = 40.0f;
constexpr float CallSpeed = 6.0f;
constexpr float CallSlowSpeed = 4.0f;
constexpr float CallNearSpeed = 2.0f;
constexpr float CallSlowDistance = 5.0f;
//! How far from the caller the horse stops.
constexpr float ApproachDistance = 3.0f;
//! The horse is satisfied when it is this close to the caller.
constexpr float GreetDistance = 8.0f;
//! How far from the caller to look for walkable ground.
constexpr float CallerGroundDistance = 8.0f;
constexpr uint32_t CallPathCountMax = 5;
//! Friendliness, out of 100, from which the horse follows the caller for a while.
constexpr float FollowCallerFriendliness = 60.0f;
constexpr float CallAnger = 10.0f;
constexpr float AngerLimitMin = 40.0f;
constexpr float AngerLimitMax = 70.0f;
constexpr double AngerResetDelay = 60.0;
//! How far the other horses notice that a horse got angry.
constexpr float AngerNoticeDistance = 15.0f;

//! Where the horses leave the ranch, `RANCH_PORTAL_POS` of the original script.
constexpr RanchGround::Point PortalPoint{-11.8f, 27.0f};
constexpr float LeaveSpeed = 6.0f;
constexpr float LeaveSlowDistance = 5.0f;
constexpr float LeaveSlowSpeed = 2.0f;
//! Seconds for which the horse stands at the portal.
constexpr double LeaveDelay = 2.0;
//! A little shorter than the animation, so that the horse vanishes during it.
constexpr double FarewellDuration = 2.5;
//! Type of the script event which plays the effect of a horse leaving the ranch,
//! `SC_EVENT_HORSE_LEAVE_RANCH` of the game client.
constexpr uint32_t HorseLeaveRanchEvent = 2002;

//! Seconds between the measurements of the speed of a player.
constexpr float PlayerMeasureTime = 0.25f;
//! Seconds after which the last known speed of a player is not relevant anymore.
constexpr float PlayerStaleTime = 1.0f;

//! Flags of the character states which the client groups as jumping and rearing up.
constexpr uint64_t JumpStateFlag = 0x8000;
constexpr uint64_t CourbetteStateFlag = 0x8000000;

//! Results of a call, as `HorseCall_` of the game client.
enum CallResult : uint32_t
{
  CallIgnored = 0,
  CallNotIgnored = 1,
  CallFollowing = 2
};

//! States of the horse, by their order in `body_ranch_horse.lua`.
//! The client ignores the state 0.
enum HorseState : uint32_t
{
  GrazeIdle = 1,
  WayLost = 9,
  EatFood = 12,
  EatFoodEnd = 13,
  Displeased = 15
};

constexpr double WayLostDuration = 2.83;
constexpr double DispleasedDuration = 4.3;

//! Ways to look at something, from `aistate.lua`.
enum GazeType : uint32_t
{
  GazeNone = 0,
  GazeFavor = 2
};

// Points of the `horse_point` nodes in ranch_00.abin, the places of the group actions.
// Relative to the start point, as all the positions on the ranch.

constexpr std::array NormalPoints{
  RanchGround::Point{-1.7f, -40.1f}, RanchGround::Point{-1.7f, -38.3f}};
constexpr std::array GreedyPoints{
  RanchGround::Point{40.5f, 6.3f}, RanchGround::Point{40.7f, 8.1f}};
//! The busy and the excited horses go through these points.
constexpr std::array RoutePoints{
  RanchGround::Point{30.1f, -0.2f}, RanchGround::Point{6.1f, 1.0f},
  RanchGround::Point{-8.1f, -11.1f}, RanchGround::Point{-19.5f, -5.1f},
  RanchGround::Point{-17.3f, 12.1f}, RanchGround::Point{-5.2f, 8.1f},
  RanchGround::Point{-1.9f, 23.8f}, RanchGround::Point{12.5f, 22.4f},
  RanchGround::Point{20.0f, 34.8f}, RanchGround::Point{35.9f, 27.3f},
  RanchGround::Point{52.6f, 34.4f}, RanchGround::Point{61.6f, 20.7f},
  RanchGround::Point{77.1f, 15.0f}, RanchGround::Point{95.8f, 8.9f},
  RanchGround::Point{77.8f, -1.2f}, RanchGround::Point{65.0f, 5.6f},
  RanchGround::Point{47.3f, 10.8f}, RanchGround::Point{25.9f, 13.7f}};
constexpr std::array IndividualPoints{
  RanchGround::Point{11.5f, -50.3f}, RanchGround::Point{-8.7f, -33.3f},
  RanchGround::Point{-37.0f, -19.8f}, RanchGround::Point{-3.8f, -3.1f},
  RanchGround::Point{33.1f, 6.6f}, RanchGround::Point{73.5f, 9.8f},
  RanchGround::Point{86.5f, -16.3f}, RanchGround::Point{38.6f, -44.2f},
  RanchGround::Point{40.0f, -83.5f}};
constexpr std::array ExcitedPoints{
  RanchGround::Point{-16.6f, -5.7f}, RanchGround::Point{-16.6f, -4.2f}};
constexpr std::array GloomyPoints{
  RanchGround::Point{-61.9f, -38.6f}, RanchGround::Point{-60.1f, 32.8f},
  RanchGround::Point{-15.3f, 41.4f}, RanchGround::Point{26.2f, 52.6f},
  RanchGround::Point{106.7f, 37.7f}, RanchGround::Point{111.0f, 36.7f}};
constexpr std::array PairingPoints{
  RanchGround::Point{15.3f, -53.4f}, RanchGround::Point{-6.8f, -37.2f},
  RanchGround::Point{-31.3f, -37.4f}, RanchGround::Point{-10.4f, -61.9f},
  RanchGround::Point{12.1f, -68.2f}};
constexpr std::array TiredPoints{
  RanchGround::Point{-20.4f, -15.1f}, RanchGround::Point{-20.2f, -13.0f}};
//! The parade goes through these points.
constexpr std::array ParadePoints{
  RanchGround::Point{-24.8f, -17.4f}, RanchGround::Point{-15.5f, 7.4f},
  RanchGround::Point{7.3f, 27.4f}, RanchGround::Point{19.0f, 41.6f},
  RanchGround::Point{47.9f, 30.1f}, RanchGround::Point{62.1f, 6.2f},
  RanchGround::Point{89.6f, 2.3f}, RanchGround::Point{90.3f, -27.6f},
  RanchGround::Point{75.0f, -54.6f}, RanchGround::Point{28.8f, -68.9f},
  RanchGround::Point{-1.1f, -64.8f}, RanchGround::Point{-28.7f, -48.0f},
  RanchGround::Point{-36.0f, -22.9f}, RanchGround::Point{-34.0f, -11.9f}};

//! How far from the point of its group action a horse goes.
constexpr float GroupPointSpread = 6.0f;
//! How far from the point of its group action a horse can be when the ranch is entered.
constexpr float SpawnSpread = 10.0f;
//! The horses without a special group action are all over the paddock when the ranch is entered.
constexpr std::array PaddockCenter{RanchGround::Point{1.5f, -38.0f}};
constexpr float PaddockSpread = 20.0f;
//! How many spots are compared to find the one with the most room for a horse.
constexpr uint32_t SpawnAttemptCount = 300;
//! How far from a point to look for walkable ground.
constexpr float PointGroundDistance = 15.0f;

std::span<const RanchGround::Point> GetGroupPoints(const MountGroupAction action)
{
  switch (action)
  {
    case MountGroupAction::Greedy:
      return GreedyPoints;
    case MountGroupAction::Busy:
      return RoutePoints;
    case MountGroupAction::Individual:
      return IndividualPoints;
    case MountGroupAction::Excited:
      return ExcitedPoints;
    case MountGroupAction::Gloomy:
      return GloomyPoints;
    case MountGroupAction::Pairing:
      return PairingPoints;
    case MountGroupAction::Tired:
      return TiredPoints;
    case MountGroupAction::Parade:
      return ParadePoints;
    case MountGroupAction::Normal:
      break;
  }

  return NormalPoints;
}

//! Returns whether the horses act on their own, instead of following a leader.
bool IsIndividual(const MountGroupAction action)
{
  return action == MountGroupAction::Individual
    || action == MountGroupAction::Gloomy
    || action == MountGroupAction::Pairing
    || action == MountGroupAction::Excited;
}

//! Returns whether the horses never stand still for long.
bool IsRestless(const MountGroupAction action)
{
  return action == MountGroupAction::Excited || action == MountGroupAction::Parade;
}

RanchGround::Point GetDirection(const RanchGround::Point from, const RanchGround::Point to)
{
  const float distance = RanchGround::GetDistance(from, to);
  if (distance < 0.001f)
    return {.x = 1.0f, .z = 0.0f};
  return {.x = (to.x - from.x) / distance, .z = (to.z - from.z) / distance};
}

float GetPathLength(RanchGround::Point origin, const std::vector<RanchGround::Point>& path)
{
  float length = 0.0f;
  for (const auto& point : path)
  {
    length += RanchGround::GetDistance(origin, point);
    origin = point;
  }
  return length;
}

//! Returns whether the path is much longer than the straight line to its end.
bool IsDetour(
  const RanchGround::Point origin,
  const std::vector<RanchGround::Point>& path,
  const float maxDetour)
{
  return GetPathLength(origin, path)
    > maxDetour * RanchGround::GetDistance(origin, path.back());
}

//! Shortens the path so that it ends at a distance from its original end.
void ShortenPath(
  const RanchGround::Point origin,
  std::vector<RanchGround::Point>& path,
  float distance)
{
  while (not path.empty())
  {
    const auto start = path.size() > 1 ? path[path.size() - 2] : origin;
    auto& end = path.back();
    const float length = RanchGround::GetDistance(start, end);
    if (length > distance)
    {
      const auto direction = GetDirection(start, end);
      end = {
        .x = end.x - direction.x * distance,
        .z = end.z - direction.z * distance};
      return;
    }

    distance -= length;
    path.pop_back();
  }
}

//! Returns whether the point is ahead, within the distance and the angle the horses watch.
bool IsAhead(
  const RanchGround::Point position,
  const RanchGround::Point direction,
  const RanchGround::Point point)
{
  const auto toPoint = GetDirection(position, point);
  return direction.x * toPoint.x + direction.z * toPoint.z >= WatchCosine;
}

std::array<float, 3> ToPosition(const RanchGround::Point point)
{
  return {point.x, RanchGround::GetHeight(point), point.z};
}

} // anon namespace

RanchHerd::RanchHerd()
  : _randomEngine(std::random_device{}())
{
}

void RanchHerd::AddClient(const ClientId clientId)
{
  std::scoped_lock lock(_mutex);
  _clients[clientId] = {
    .placementTime = _time,
    .loadTimeout = _time + ClientLoadTimeout};
}

void RanchHerd::RemoveClient(const ClientId clientId)
{
  std::scoped_lock lock(_mutex);
  _clients.erase(clientId);
  _players.erase(clientId);

  // The horses get new places when somebody enters again.
  if (_clients.empty())
    _horses.clear();
}

void RanchHerd::UpdatePlayer(
  const ClientId clientId,
  const PlayerUpdate& update,
  const Clock::time_point now)
{
  std::scoped_lock lock(_mutex);
  const auto clientIter = _clients.find(clientId);
  if (clientIter == _clients.end())
    return;

  auto& client = clientIter->second;
  if (client.isLoading)
  {
    client.isLoading = false;
    client.placementTime = _time;
  }

  const auto [playerIter, isNew] = _players.try_emplace(clientId);
  auto& player = playerIter->second;
  if (isNew)
  {
    player.measuredPosition = update.position;
    player.measuredTime = now;
  }

  player.oid = update.oid;
  player.isOwner = update.isOwner;
  player.position = update.position;
  player.isLeaping = (update.state & (JumpStateFlag | CourbetteStateFlag)) != 0;
  player.updateTime = now;

  const float elapsedSeconds = std::chrono::duration<float>(now - player.measuredTime).count();
  if (elapsedSeconds >= PlayerMeasureTime)
  {
    const float distance = RanchGround::GetDistance(player.measuredPosition, player.position);
    player.speed = distance / elapsedSeconds;
    if (distance > 0.1f)
      player.direction = GetDirection(player.measuredPosition, player.position);
    player.measuredPosition = player.position;
    player.measuredTime = now;
  }
}

void RanchHerd::SetHorseTraits(TraitsMap traits)
{
  std::scoped_lock lock(_mutex);
  _traits = std::move(traits);
}

void RanchHerd::RespawnHorse(const data::Uid horseUid)
{
  std::scoped_lock lock(_mutex);
  const auto horseIter = _horses.find(horseUid);
  if (horseIter != _horses.end())
    horseIter->second.spawnTime = _time + SpawnDelay;
}

void RanchHerd::ReplaceHorse(const data::Uid horseUid, const data::Uid newHorseUid)
{
  std::scoped_lock lock(_mutex);
  auto horseNode = _horses.extract(horseUid);
  if (horseNode.empty())
    return;

  // The new horse does not know about the call.
  auto& horse = horseNode.mapped();
  if (horse.activity == Activity::Called)
    EndCall(horse);

  horseNode.key() = newHorseUid;
  _horses.erase(newHorseUid);
  _horses.insert(std::move(horseNode));
}

bool RanchHerd::ReleaseHorse(const data::Uid horseUid)
{
  std::scoped_lock lock(_mutex);
  const auto horseIter = _horses.find(horseUid);
  if (_clients.empty() || horseIter == _horses.end())
    return false;

  auto& horse = horseIter->second;
  if (horse.activity == Activity::Leaving)
    return true;
  if (horse.activity == Activity::Called)
    EndCall(horse);

  StopGaze(horse);
  horse.activity = Activity::Leaving;
  horse.leaveStep = LeaveStep::Walk;
  horse.activeTime = _time;
  horse.groupMove.reset();
  horse.fleeTime.reset();
  horse.isParadeLeader = false;
  horse.isGroupMoving = false;

  const auto portal = RanchGround::FindNearestWalkablePoint(PortalPoint, PointGroundDistance);
  auto path = portal
    ? RanchGround::FindPath(horse.position, *portal)
    : std::vector<Point>{};
  if (path.empty())
  {
    // The horse says goodbye where it is.
    StopWalking(horse);
    LookAt(horse, PortalPoint);
    return true;
  }

  horse.path.clear();
  SetSpeed(horse, horse.traits.isFoal ? FoalSpeed : LeaveSpeed);
  StartPath(horse, std::move(path));
  return true;
}

void RanchHerd::CallHorse(const ClientId clientId, const tracker::Oid horseOid)
{
  std::scoped_lock lock(_mutex);
  const auto playerIter = _players.find(clientId);
  if (playerIter == _players.end() || not playerIter->second.isOwner)
    return;
  const auto& player = playerIter->second;

  const auto horseIter = std::ranges::find_if(
    _horses,
    [horseOid](const auto& entry)
    {
      return entry.second.oid == horseOid;
    });
  if (horseIter == _horses.end() || horseIter->second.activity == Activity::Leaving)
    return;
  auto& horse = horseIter->second;

  if (horse.activity == Activity::Called)
    SendEvent(MissionEvent::EVENT_CALL_NPC_RESULT, player.oid, CallFollowing);
  else if (RanchGround::GetDistance(horse.position, player.position) <= CallDistance)
    StartCall(horse, player.oid);
}

void RanchHerd::Tick(
  const tracker::RanchTracker::ObjectMap& trackedHorses,
  const Clock::time_point now,
  const SendFunction& send)
{
  std::scoped_lock lock(_mutex);

  const float secondsSinceLastTick = std::chrono::duration<float>(now - _lastTickTime).count();
  if (secondsSinceLastTick < TickInterval)
    return;
  _lastTickTime = now;

  UpdateHorses(trackedHorses);

  float remainingSeconds = std::min(secondsSinceLastTick, MaxTickTime);
  while (remainingSeconds > 0.0f)
  {
    const float elapsedSeconds = std::min(remainingSeconds, StepTime);
    Step(elapsedSeconds);
    remainingSeconds -= elapsedSeconds;
  }

  for (auto& [clientId, client] : _clients)
  {
    // A client which is still loading gets the horses placed instead,
    // but it has to know about those which are gone.
    for (const auto& command : _commands)
    {
      if (not client.isLoading || std::holds_alternative<protocol::AcCmdRCMobDead>(command))
        send(clientId, command);
    }

    if (not client.placementTime || _time < *client.placementTime)
      continue;

    if (_time >= client.loadTimeout)
      client.isLoading = false;

    if (client.isLoading)
      client.placementTime = _time + LoadingPlacementInterval;
    else if (client.placementCount < PlacementIntervals.size())
      client.placementTime = _time + PlacementIntervals[client.placementCount++];
    else
      client.placementTime.reset();

    for (const auto& horse : _horses | std::views::values)
    {
      if (client.isLoading)
      {
        // The client creates all the horses at the same spot unless it is told where to add them.
        send(clientId, protocol::AcCmdRCMobAddMob{
          .name = horse.traits.isFoal ? "ranch_foal" : "ranch_horse",
          .mobOid = horse.oid,
          .position = ToPosition(horse.position)});
        continue;
      }

      for (const auto& command : GetPlacementCommands(horse))
        send(clientId, command);
    }
  }

  _commands.clear();
}

void RanchHerd::Step(const float elapsedSeconds)
{
  _time += elapsedSeconds;

  for (auto& [horseUid, horse] : _horses)
  {
    TickHorse(horseUid, horse, elapsedSeconds);
  }

  std::erase_if(
    _horses,
    [](const auto& entry)
    {
      const auto& horse = entry.second;
      return horse.activity == Activity::Leaving && horse.leaveStep == LeaveStep::Gone;
    });
}

void RanchHerd::UpdateHorses(const tracker::RanchTracker::ObjectMap& trackedHorses)
{
  std::erase_if(
    _horses,
    [&trackedHorses](const auto& entry)
    {
      return entry.second.activity != Activity::Leaving
        && not trackedHorses.contains(entry.first);
    });

  for (const auto& [horseUid, horseOid] : trackedHorses)
  {
    const auto traitsIter = _traits.find(horseUid);
    const auto horseIter = _horses.find(horseUid);
    if (horseIter == _horses.end())
    {
      _horses.emplace(
        horseUid,
        CreateHorse(
          horseOid,
          traitsIter == _traits.end() ? RanchHorseTraits{} : traitsIter->second));
      continue;
    }

    auto& horse = horseIter->second;
    if (horse.activity == Activity::Leaving)
      continue;
    if (traitsIter != _traits.end())
      horse.traits = traitsIter->second;
    if (horse.groupAction != horse.traits.groupAction)
      ChangeGroupAction(horseUid, horse);
  }

  UpdatePairs();
}

void RanchHerd::UpdatePairs()
{
  const auto canPair = [](const Horse& horse)
  {
    return horse.groupAction == MountGroupAction::Pairing
      && not horse.traits.isFoal
      && horse.activity != Activity::Leaving;
  };

  for (auto& [horseUid, horse] : _horses)
  {
    const auto pairIter = _horses.find(horse.pairUid);
    if (not canPair(horse)
      || pairIter == _horses.end()
      || not canPair(pairIter->second)
      || pairIter->second.pairUid != horseUid)
    {
      horse.pairUid = data::InvalidUid;
    }
  }

  for (auto& [horseUid, horse] : _horses)
  {
    if (not canPair(horse) || horse.pairUid != data::InvalidUid)
      continue;

    Horse* nearestHorse = nullptr;
    data::Uid nearestUid = data::InvalidUid;
    for (auto& [otherUid, other] : _horses)
    {
      if (otherUid == horseUid || not canPair(other) || other.pairUid != data::InvalidUid)
        continue;
      if (nearestHorse
        && RanchGround::GetDistance(horse.position, other.position)
          >= RanchGround::GetDistance(horse.position, nearestHorse->position))
      {
        continue;
      }

      nearestHorse = &other;
      nearestUid = otherUid;
    }

    if (not nearestHorse)
      continue;

    horse.pairUid = nearestUid;
    nearestHorse->pairUid = horseUid;
    nearestHorse->groupMove = GroupMove{
      .target = horse.groupMove ? horse.groupMove->target : horse.position,
      .spread = PairingSpread,
      .speed = RelocationSpeed};
  }
}

RanchHerd::Horse RanchHerd::CreateHorse(
  const tracker::Oid oid,
  const RanchHorseTraits& traits)
{
  Horse horse;
  horse.oid = oid;
  horse.traits = traits;
  horse.groupAction = traits.groupAction;
  horse.speed = GetDefaultSpeed(horse);
  horse.sentSpeed = horse.speed;

  // The foals stay in the paddock.
  const bool isInPaddock = traits.isFoal || horse.groupAction == MountGroupAction::Normal;
  const auto points = isInPaddock
    ? std::span<const Point>{PaddockCenter}
    : GetGroupPoints(horse.groupAction);
  std::uniform_int_distribution<size_t> pointDistribution(0, points.size() - 1);

  // Scatter the horses by choosing the spot which is the farthest from the others.
  horse.position = points.front();
  float mostRoom = -1.0f;
  for (uint32_t attempt = 0; attempt < SpawnAttemptCount; ++attempt)
  {
    const auto point = RollPoint(
      horse,
      points[pointDistribution(_randomEngine)],
      isInPaddock ? PaddockSpread : SpawnSpread);
    if (not point)
      continue;

    float room = std::numeric_limits<float>::max();
    for (const auto& other : _horses | std::views::values)
    {
      room = std::min(room, RanchGround::GetDistance(*point, other.position));
    }
    if (room <= mostRoom)
      continue;

    horse.position = *point;
    mostRoom = room;
  }

  const float angle = RollFloat(0.0f, 2.0f * std::numbers::pi_v<float>);
  horse.direction = {.x = std::cos(angle), .z = std::sin(angle)};

  horse.pivot = horse.position;
  horse.spawnTime = _time + SpawnDelay;
  horse.activeTime = _time + RollFloat(SpawnRestMin, SpawnRestMax);
  if (traits.isFoal)
    horse.activeTime += RollFloat(FoalSpawnRestMin, FoalSpawnRestMax);
  horse.routeIndex = pointDistribution(_randomEngine);

  return horse;
}

void RanchHerd::ChangeGroupAction(const data::Uid horseUid, Horse& horse)
{
  horse.groupAction = horse.traits.groupAction;
  horse.isParadeLeader = false;
  horse.groupMove.reset();
  if (horse.traits.isFoal)
    return;

  const auto points = GetGroupPoints(horse.groupAction);
  std::uniform_int_distribution<size_t> pointDistribution(0, points.size() - 1);

  Point target = points[pointDistribution(_randomEngine)];
  if (horse.groupAction == MountGroupAction::Individual)
  {
    // Choose a point which is not taken by another horse.
    for (uint32_t attempt = 0; attempt < AttemptCount; ++attempt)
    {
      const bool isTaken = std::ranges::any_of(
        _horses,
        [horseUid, target](const auto& entry)
        {
          const auto& [otherUid, other] = entry;
          return otherUid != horseUid
            && other.groupMove
            && RanchGround::GetDistance(other.groupMove->target, target) < IndividualDistance;
        });
      if (not isTaken)
        break;
      target = points[pointDistribution(_randomEngine)];
    }
  }

  horse.routeIndex = pointDistribution(_randomEngine);
  horse.groupMove = GroupMove{
    .target = target,
    .spread = GroupPointSpread,
    .speed = std::max(RelocationSpeed, GetDefaultSpeed(horse))};
}

void RanchHerd::TickHorse(
  const data::Uid horseUid,
  Horse& horse,
  const float elapsedSeconds)
{
  if (horse.spawnTime && _time >= *horse.spawnTime)
  {
    horse.spawnTime.reset();
    std::ranges::move(GetPlacementCommands(horse), std::back_inserter(_commands));
  }

  if (not horse.path.empty())
    Walk(horse, elapsedSeconds);

  if (horse.idleStateTime && _time >= *horse.idleStateTime)
    SetState(horse, GrazeIdle);

  if (_time < horse.activeTime)
    return;

  switch (horse.activity)
  {
    case Activity::Spawned:
      TickSpawned(horse);
      break;
    case Activity::Free:
      TickFree(horseUid, horse);
      break;
    case Activity::Fleeing:
      TickFleeing(horse);
      break;
    case Activity::Called:
      TickCalled(horseUid, horse);
      break;
    case Activity::Leaving:
      TickLeaving(horse);
      break;
  }
}

void RanchHerd::Walk(Horse& horse, const float elapsedSeconds)
{
  const Point target = horse.path.front();
  const float distance = RanchGround::GetDistance(horse.position, target);
  const float step = horse.speed * elapsedSeconds;

  const bool isAtTarget = distance <= step;
  if (horse.path.size() > 1)
  {
    // The clients are a little behind, so check whether they can turn from there.
    const float delayedDistance = horse.speed * ClientDelay;
    const Point clientPosition{
      .x = horse.position.x - horse.direction.x * delayedDistance,
      .z = horse.position.z - horse.direction.z * delayedDistance};
    const bool canTurn = RanchGround::IsLineWalkable(clientPosition, horse.path[1]);

    if (canTurn && distance <= std::max(TurnDistance, horse.speed * TurnTime))
    {
      horse.path.erase(horse.path.begin());
      SendMove(horse);
      return;
    }

    if (isAtTarget && not canTurn && distance > 0.0f)
    {
      // Stay at the corner for a moment, so that the clients get there too.
      horse.position = target;
      return;
    }
  }

  if (isAtTarget)
  {
    horse.position = target;
    horse.path.erase(horse.path.begin());
    if (not horse.path.empty())
      SendMove(horse);
    return;
  }

  horse.direction = GetDirection(horse.position, target);
  horse.position.x += horse.direction.x * step;
  horse.position.z += horse.direction.z * step;
}

void RanchHerd::TickSpawned(Horse& horse)
{
  if (horse.traits.isFoal && not horse.traits.isNamed)
    return;

  BecomeFree(horse);
}

void RanchHerd::TickFree(const data::Uid horseUid, Horse& horse)
{
  if (_time >= horse.angerResetTime)
  {
    horse.anger = 0.0f;
    horse.angerResetTime = _time + AngerResetDelay;
  }

  if (horse.fleeTime)
  {
    if (_time >= *horse.fleeTime)
      Flee(horse);
    return;
  }

  if (const auto* player = FindNearestPlayer(horse.position))
  {
    const float distance = RanchGround::GetDistance(horse.position, player->position);
    if (distance < FleeDistance && IsThreatening(*player))
    {
      // Hesitate a little, so that the horses do not start all at once.
      const float delay = RollFloat(0.0f, FleeDelayMax);
      if (delay < FleeDelayMin)
        Flee(horse);
      else
        horse.fleeTime = _time + delay;
      return;
    }

    if (distance <= PlayerTooCloseDistance && horse.path.empty() && not horse.traits.isFoal)
    {
      horse.moveTime = _time;
      horse.isMakingWay = true;
    }
  }

  if (horse.gazeOid != tracker::InvalidEntityOid && _time >= horse.gazeEndTime)
    StopGaze(horse);

  if (horse.groupMove)
  {
    StartGroupMove(horse);
    return;
  }

  if (not horse.path.empty())
  {
    WatchPath(horseUid, horse);
    return;
  }

  if (not horse.isMakingWay)
  {
    if (horse.biteCount > 0)
    {
      Graze(horse);
      return;
    }

    if (horse.displeasedTime && _time >= *horse.displeasedTime)
    {
      horse.displeasedTime.reset();
      PlayState(horse, Displeased, DispleasedDuration);
    }

    if (horse.hasArrived)
    {
      horse.hasArrived = false;
      Rest(horseUid, horse);
    }
  }

  if (const auto* gazedPlayer = FindPlayer(horse.gazeOid))
  {
    if (RanchGround::GetDistance(horse.position, gazedPlayer->position) > GazeAtPlayerMaxDistance)
      StopGaze(horse);
  }

  if (_time >= horse.moveTime)
    StartWalking(horseUid, horse);
}

void RanchHerd::TickFleeing(Horse& horse)
{
  if (horse.path.empty())
  {
    SetSpeed(horse, GetDefaultSpeed(horse));
    BecomeFree(horse);
    return;
  }

  if (not horse.traits.isFoal && GetRemainingDistance(horse) < FleeSlowDistance)
    SetSpeed(horse, FleeSlowSpeed);
}

void RanchHerd::BecomeFree(Horse& horse)
{
  horse.activity = Activity::Free;
  horse.hasArrived = true;
  horse.isMakingWay = false;
  horse.moveTime = _time;
  horse.followTime = _time;
  horse.friendlyTime = _time + RollFloat(FriendlyIntervalMin, FriendlyIntervalMax);
  horse.displeasedTime.reset();
  horse.fleeTime.reset();
}

void RanchHerd::Graze(Horse& horse)
{
  if (_time < horse.biteTime)
    return;

  if (not horse.isEating)
  {
    SetState(horse, EatFood);
    horse.isEating = true;
  }

  horse.biteTime = _time + RollFloat(5.0f, 7.0f);
  --horse.biteCount;

  if (horse.biteCount == 0)
    SetState(horse, EatFoodEnd);
}

void RanchHerd::Rest(const data::Uid horseUid, Horse& horse)
{
  const bool wasGroupMoving = std::exchange(horse.isGroupMoving, false);
  horse.slowsDown = false;
  SetSpeed(horse, GetDefaultSpeed(horse));

  const auto* nearestPlayer = FindNearestPlayer(horse.position);
  const bool isParading = wasGroupMoving && horse.groupAction == MountGroupAction::Parade;
  if (not isParading
    && (FindNearbyHorse(horseUid, horse, horse.position, CrowdedDistance)
      || (nearestPlayer
        && RanchGround::GetDistance(horse.position, nearestPlayer->position) < CrowdedDistance)))
  {
    horse.moveTime = _time + CrowdedRest;
    return;
  }

  if (horse.traits.isFoal)
  {
    if (RollChance(GazeChance)
      && nearestPlayer
      && RanchGround::GetDistance(horse.position, nearestPlayer->position) <= GazeAtPlayerDistance)
    {
      LookAt(horse, nearestPlayer->position);
    }

    horse.moveTime = _time + RollFloat(FoalRestMin, RestMax);
    return;
  }

  if (IsRestless(horse.groupAction))
  {
    horse.moveTime = _time;
    return;
  }

  float grazeRatio = 1.0f;
  if (horse.groupAction == MountGroupAction::Greedy)
    grazeRatio = GreedyGrazeRatio;
  else if (horse.groupAction == MountGroupAction::Busy)
    grazeRatio = BusyGrazeRatio;

  if (RollChance(GrazeChance * grazeRatio))
  {
    horse.biteCount = std::max(
      1u, static_cast<uint32_t>(RollFloat(BiteCountMin, BiteCountMax) * grazeRatio));
    horse.biteTime = _time + RollFloat(1.0f, 2.0f);
    horse.moveTime = horse.biteTime
      + static_cast<float>(horse.biteCount) * BiteDuration
      + RollFloat(1.0f, 5.0f);
    return;
  }

  if (RollChance(GazeChance))
  {
    if (RollChance(GazeAtPlayerChance))
    {
      if (nearestPlayer
        && horse.traits.friendlinessStep >= 2
        && RanchGround::GetDistance(horse.position, nearestPlayer->position)
          <= GazeAtPlayerDistance)
      {
        StartGaze(horse, nearestPlayer->oid, RollFloat(5.0f, 15.0f));
      }
    }
    else if (const auto* nearbyHorse = FindNearbyHorse(
      horseUid, horse, horse.position, GazeAtHorseDistance))
    {
      StartGaze(horse, nearbyHorse->second.oid, RollFloat(10.0f, 20.0f));
    }
  }

  if (not std::exchange(horse.hasRested, true))
  {
    horse.moveTime = _time + RollFloat(FirstRestMin, FirstRestMax);
  }
  else
  {
    const float restRatio = horse.groupAction == MountGroupAction::Busy ? BusyRestRatio : 1.0f;
    horse.moveTime = _time + RollFloat(RestMin, RestMax) * restRatio;
  }

  const float displeasedChance = horse.traits.feeling == HorseFeeling::VeryBad
    ? VeryBadFeelingDispleasedChance
    : BadFeelingDispleasedChance;
  if (horse.traits.feeling <= HorseFeeling::Bad && RollChance(displeasedChance))
    horse.displeasedTime = _time + RollFloat(3.0f, 8.0f);
}

void RanchHerd::StartWalking(const data::Uid horseUid, Horse& horse)
{
  StopGaze(horse);

  const bool isFoal = horse.traits.isFoal;
  if (not horse.isMakingWay && (isFoal || not IsIndividual(horse.groupAction)))
  {
    if (TryNoticeOwner(horse) || TryFollowLeader(horseUid, horse))
      return;
  }

  // The horse with the higher UID follows the other one of the pair.
  const auto pairIter = _horses.find(horse.pairUid);
  const bool hasPair = pairIter != _horses.end();
  const bool isFollowingPair = hasPair && horse.pairUid < horseUid;

  float spread = WanderSpread;
  if (isFoal)
  {
    spread = 0.0f;
  }
  else if (horse.groupAction == MountGroupAction::Excited)
  {
    horse.routeIndex = (horse.routeIndex + 1) % RoutePoints.size();
    horse.pivot = RoutePoints[horse.routeIndex];
  }
  else if (horse.groupAction == MountGroupAction::Gloomy)
  {
    spread = GloomySpread;
  }
  else if (horse.groupAction == MountGroupAction::Pairing)
  {
    spread = PairingSpread;
    if (isFollowingPair)
    {
      const auto& pair = pairIter->second;
      horse.pivot = pair.path.empty() ? pair.position : pair.path.back();
    }
  }

  const bool goesFar = isFoal
    || not (horse.groupAction == MountGroupAction::Gloomy || isFollowingPair);
  const float freeDistance = horse.groupAction == MountGroupAction::Individual && not isFoal
    ? IndividualDistance
    : CrowdedDistance;
  const bool isAway = horse.groupAction == MountGroupAction::Excited
    || RanchGround::GetDistance(horse.position, horse.pivot) > AwayDistance;

  std::uniform_int_distribution<int32_t> sideDistribution(-1, 1);
  for (uint32_t attempt = 0; attempt < AttemptCount; ++attempt)
  {
    Point destination = horse.pivot;
    if (goesFar)
    {
      // Go forward, or to the left or right of where the horse is facing.
      const int32_t side = sideDistribution(_randomEngine);
      const Point direction = side == 0
        ? horse.direction
        : Point{
            .x = static_cast<float>(side) * horse.direction.z,
            .z = static_cast<float>(-side) * horse.direction.x};

      float distance = 0.0f;
      if (isFoal)
        distance = RollFloat(FoalDistanceMin, FoalDistanceMax);
      else if (side == 0)
        distance = RollFloat(ForwardDistanceMin, ForwardDistanceMax);
      else
        distance = RollFloat(SideDistanceMin, SideDistanceMax);

      destination.x += direction.x * distance;
      destination.z += direction.z * distance;
    }
    destination.x += RollFloat(-spread, spread);
    destination.z += RollFloat(-spread, spread);

    if (not IsAllowed(horse, destination)
      || IsOccupied(horseUid, horse.pairUid, destination, freeDistance))
    {
      continue;
    }

    auto path = RanchGround::FindPath(horse.position, destination);
    if (path.empty() || (not isAway && IsDetour(horse.position, path, MaxDetour)))
      continue;

    StartPath(horse, std::move(path));
    horse.isMakingWay = false;
    horse.activeTime = _time + 1.0;

    if (hasPair && not isFollowingPair)
    {
      pairIter->second.groupMove = GroupMove{
        .target = destination,
        .spread = PairFollowSpread,
        .speed = GetDefaultSpeed(pairIter->second)};
      pairIter->second.activeTime = std::max<Time>(
        pairIter->second.activeTime, _time + RollFloat(1.0f, 3.0f));
    }
    return;
  }

  horse.isMakingWay = false;
  horse.moveTime = _time + RetryDelay;
}

void RanchHerd::WatchPath(const data::Uid horseUid, Horse& horse)
{
  if (horse.isParadeLeader)
  {
    if (GetRemainingDistance(horse) < ParadeNextDistance)
      LeadParade(horseUid, horse);
    return;
  }

  // The horses of a group run together, so they would only stop each other.
  if (horse.isGroupMoving)
  {
    if (horse.slowsDown && GetRemainingDistance(horse) < BusySlowDistance)
      SetSpeed(horse, BusySlowSpeed);
    return;
  }

  if (horse.traits.isFoal)
    return;

  const auto* nearbyHorse = FindNearbyHorse(horseUid, horse, horse.position, WatchDistance);
  if (not nearbyHorse)
    return;

  const auto& [otherUid, other] = *nearbyHorse;
  if (not IsAhead(horse.position, horse.direction, other.position))
    return;

  if (other.path.empty())
  {
    // Another horse stands in the way.
    StopWalking(horse);
    horse.activeTime = _time + RollFloat(2.0f, 5.0f);
    return;
  }

  // The horses run into each other, the one with the lower level gives way.
  const bool isColliding = IsAhead(other.position, other.direction, horse.position)
    || RanchGround::GetDistance(horse.position, other.position) < CollisionDistance;
  const bool givesWay = horse.traits.level < other.traits.level
    || (horse.traits.level == other.traits.level && horseUid > otherUid);
  if (isColliding && givesWay)
  {
    StopWalking(horse);
    horse.moveTime = _time;
    horse.isMakingWay = true;
  }
}

bool RanchHerd::TryNoticeOwner(Horse& horse)
{
  if (horse.traits.isFoal || _time < horse.friendlyTime)
    return false;

  horse.friendlyTime = _time + RollFloat(FriendlyIntervalMin, FriendlyIntervalMax);
  if (horse.traits.friendlinessStep < 2 || not RollChance(FriendlyChance))
    return false;

  const auto* owner = FindOwner();
  if (not owner || RanchGround::GetDistance(horse.position, owner->position) > CallDistance)
    return false;

  if (horse.traits.friendlinessStep >= 3 && RollChance(FriendlyApproachChance))
  {
    StartCall(horse, owner->oid);
    return true;
  }

  StartGaze(horse, owner->oid, RollFloat(5.0f, 15.0f));
  horse.moveTime = horse.gazeEndTime;
  return true;
}

bool RanchHerd::TryFollowLeader(const data::Uid horseUid, Horse& horse)
{
  if (_time < horse.followTime)
    return false;
  horse.followTime = _time + FollowInterval;

  const auto* leaderEntry = FindLeader(horse);
  if (not leaderEntry)
    return false;

  const auto& [leaderUid, leader] = *leaderEntry;
  if (leaderUid == horseUid)
  {
    if (horse.groupAction == MountGroupAction::Busy && RollChance(BusyMoveChance))
    {
      LeadBusyHerd(horseUid, horse);
      return true;
    }
    if (horse.groupAction == MountGroupAction::Parade)
    {
      LeadParade(horseUid, horse);
      return true;
    }
    return false;
  }

  const float distance = RanchGround::GetDistance(horse.position, leader.position);
  if (distance < FollowDistance || (horse.traits.isFoal && distance > FoalFollowMaxDistance))
    return false;

  for (uint32_t attempt = 0; attempt < AttemptCount; ++attempt)
  {
    const auto destination = RollPoint(horse, leader.position, FollowSpread);
    if (not destination || IsOccupied(horseUid, horse.pairUid, *destination, CrowdedDistance))
      continue;

    auto path = RanchGround::FindPath(horse.position, *destination);
    if (path.empty())
      continue;

    horse.pivot = *destination;
    StartPath(horse, std::move(path));
    return true;
  }

  return false;
}

void RanchHerd::LeadBusyHerd(const data::Uid horseUid, Horse& horse)
{
  std::uniform_int_distribution<size_t> pointDistribution(0, RoutePoints.size() - 1);
  horse.groupMove = GroupMove{
    .target = RoutePoints[pointDistribution(_randomEngine)],
    .spread = BusyMoveSpread,
    .speed = BusyMoveSpeed,
    .slowsDown = true};

  PlayState(horse, WayLost, WayLostDuration);
  horse.activeTime = _time + WayLostDuration;
  NotifyHerd(horseUid, horse, *horse.groupMove);
}

void RanchHerd::LeadParade(const data::Uid horseUid, Horse& horse)
{
  horse.isParadeLeader = true;
  horse.routeIndex = (horse.routeIndex + 1) % ParadePoints.size();
  horse.groupMove = GroupMove{
    .target = ParadePoints[horse.routeIndex],
    .spread = ParadeSpread,
    .speed = GetDefaultSpeed(horse)};

  NotifyHerd(horseUid, horse, *horse.groupMove);
}

void RanchHerd::NotifyHerd(
  const data::Uid horseUid,
  const Horse& horse,
  const GroupMove& groupMove)
{
  for (auto& [otherUid, other] : _horses)
  {
    if (otherUid == horseUid
      || other.traits.isFoal
      || other.activity != Activity::Free
      || other.groupAction != horse.groupAction
      || RanchGround::GetDistance(horse.position, other.position) >= GroupMoveRange)
    {
      continue;
    }

    other.groupMove = groupMove;
    other.isParadeLeader = false;
    other.activeTime = std::max(other.activeTime, horse.activeTime) + RollFloat(1.0f, 3.0f);
  }
}

void RanchHerd::StartGroupMove(Horse& horse)
{
  const auto groupMove = *horse.groupMove;
  horse.groupMove.reset();

  for (uint32_t attempt = 0; attempt < AttemptCount; ++attempt)
  {
    const auto destination = RollPoint(horse, groupMove.target, groupMove.spread);
    if (not destination)
      continue;

    auto path = RanchGround::FindPath(horse.position, *destination);
    if (path.empty())
      continue;

    SetSpeed(horse, groupMove.speed);
    horse.pivot = *destination;
    horse.isGroupMoving = true;
    horse.slowsDown = groupMove.slowsDown;
    StartPath(horse, std::move(path));
    return;
  }
}

void RanchHerd::Flee(Horse& horse)
{
  horse.fleeTime.reset();
  horse.isParadeLeader = false;
  horse.isGroupMoving = false;

  const auto* player = FindNearestPlayer(horse.position);
  if (not player)
    return;

  // Run to the side of where the player is heading, or away from them if there is no space.
  const float side = RollChance(0.5f) ? 1.0f : -1.0f;
  const std::array directions{
    Point{.x = player->direction.z * side, .z = -player->direction.x * side},
    Point{.x = -player->direction.z * side, .z = player->direction.x * side},
    GetDirection(player->position, horse.position)};

  for (const auto& direction : directions)
  {
    const float length = RollFloat(FleeLengthMin, FleeLengthMax);
    const Point destination{
      .x = horse.position.x + direction.x * length + RollFloat(-FleeSpread, FleeSpread),
      .z = horse.position.z + direction.z * length + RollFloat(-FleeSpread, FleeSpread)};
    if (not IsAllowed(horse, destination))
      continue;

    auto path = RanchGround::FindPath(horse.position, destination);
    if (path.empty() || IsDetour(horse.position, path, FleeMaxDetour))
      continue;

    horse.activity = Activity::Fleeing;
    SetSpeed(horse, horse.traits.isFoal ? FoalSpeed : FleeSpeed);
    StartPath(horse, std::move(path));
    return;
  }

  // The horse is cornered.
  horse.activeTime = _time + 1.0;
}

void RanchHerd::StartCall(Horse& horse, const tracker::Oid callerOid)
{
  StopGaze(horse);
  horse.activity = Activity::Called;
  horse.call = {.callerOid = callerOid};
  horse.fleeTime.reset();
  horse.isParadeLeader = false;
  horse.isGroupMoving = false;

  SendEvent(MissionEvent::EVENT_CALLED_NPC, horse.oid, callerOid);

  if (horse.traits.isFoal)
  {
    // A foal only looks.
    horse.call.step = CallStep::Gaze;
    horse.call.stepEndTime = _time + RollFloat(3.0f, 4.0f);
    horse.activeTime = _time;
    StartGaze(horse, callerOid, horse.call.stepEndTime - _time);
    return;
  }

  horse.activeTime = _time + RollFloat(0.0f, 1.0f);
}

void RanchHerd::TickCalled(const data::Uid horseUid, Horse& horse)
{
  auto& call = horse.call;
  const auto* caller = FindPlayer(call.callerOid);
  if (not caller || (call.followEndTime && _time >= *call.followEndTime))
  {
    EndCall(horse);
    return;
  }

  switch (call.step)
  {
    case CallStep::Answer:
      AnswerCall(horseUid, horse);
      break;

    case CallStep::Look:
      LookAtCaller(horse, *caller);
      break;

    case CallStep::Gaze:
      if (_time >= call.stepEndTime)
        EndCall(horse);
      break;

    case CallStep::Accept:
      SendEvent(MissionEvent::EVENT_CALL_NPC_RESULT, call.callerOid, CallFollowing);
      call.step = CallStep::FindPath;
      break;

    case CallStep::FindPath:
      FindPathToCaller(horse, *caller);
      break;

    case CallStep::Approach:
      ApproachCaller(horse, *caller);
      break;

    case CallStep::Greet:
    {
      if (_time < call.stepEndTime)
        break;

      const float friendliness = static_cast<float>(horse.traits.friendliness) / 10.0f;
      if (friendliness < FollowCallerFriendliness)
      {
        EndCall(horse);
        break;
      }

      // Follow the caller for a while.
      call.followEndTime = _time + 3.0 + (friendliness - FollowCallerFriendliness);
      StartGaze(horse, call.callerOid, *call.followEndTime - _time);
      call.step = CallStep::Approach;
      break;
    }
  }
}

void RanchHerd::AnswerCall(const data::Uid horseUid, Horse& horse)
{
  if (horse.traits.friendlinessStep >= 2)
  {
    SendEvent(MissionEvent::EVENT_CALL_NPC_RESULT, horse.call.callerOid, CallNotIgnored);
    horse.call.step = CallStep::Look;
    return;
  }

  SendEvent(MissionEvent::EVENT_CALL_NPC_RESULT, horse.call.callerOid, CallIgnored);

  // The horse gets angry if it is called too often.
  horse.anger += CallAnger;
  horse.angerResetTime = _time + AngerResetDelay;
  const bool isAngry = horse.anger >= RollFloat(AngerLimitMin, AngerLimitMax);
  EndCall(horse);
  if (not isAngry)
    return;

  horse.anger = 0.0f;
  StopWalking(horse);
  PlayState(horse, Displeased, DispleasedDuration);
  horse.activeTime = _time + DispleasedDuration;

  for (auto& [otherUid, other] : _horses)
  {
    if (otherUid != horseUid
      && other.activity == Activity::Free
      && not other.traits.isFoal
      && other.path.empty()
      && RanchGround::GetDistance(horse.position, other.position) < AngerNoticeDistance)
    {
      StartGaze(other, horse.oid, RollFloat(5.0f, 8.0f));
    }
  }
}

void RanchHerd::LookAtCaller(Horse& horse, const Player& caller)
{
  auto& call = horse.call;
  StopWalking(horse);
  horse.activeTime = _time + RollFloat(0.0f, 0.5f);

  if (horse.traits.friendlinessStep == 2)
  {
    SetState(horse, horse.isEating ? EatFoodEnd : GrazeIdle);
    call.stepEndTime = _time + RollFloat(5.0f, 15.0f);
    call.step = CallStep::Gaze;
    StartGaze(horse, caller.oid, call.stepEndTime - _time);
    return;
  }

  LookAt(horse, caller.position);
  SendEvent(MissionEvent::EVENT_NPC_FOLLOW_START, horse.oid, call.callerOid);
  call.step = CallStep::Accept;
}

void RanchHerd::FindPathToCaller(Horse& horse, const Player& caller)
{
  auto& call = horse.call;
  ++call.pathCount;

  // While the horse only follows the caller, it can look for a path as often as it needs.
  if (call.followEndTime || call.pathCount <= CallPathCountMax)
  {
    if (const auto ground = RanchGround::FindNearestWalkablePoint(
      caller.position, CallerGroundDistance))
    {
      auto path = RanchGround::FindPath(horse.position, *ground);
      ShortenPath(horse.position, path, ApproachDistance);
      if (not path.empty())
      {
        SetSpeed(horse, CallSpeed);
        StartPath(horse, std::move(path));
      }
    }
  }

  call.step = CallStep::Approach;
}

void RanchHerd::ApproachCaller(Horse& horse, const Player& caller)
{
  auto& call = horse.call;
  const float distance = RanchGround::GetDistance(horse.position, caller.position);

  if (not horse.path.empty())
  {
    if (GetRemainingDistance(horse) >= CallSlowDistance)
      SetSpeed(horse, CallSpeed);
    else if (horse.speed == CallSpeed)
      SetSpeed(horse, distance <= CallSlowDistance ? CallNearSpeed : CallSlowSpeed);
    return;
  }

  if (call.followEndTime)
  {
    if (distance > GreetDistance)
      call.step = CallStep::FindPath;
    horse.activeTime = _time + RollFloat(1.0f, 3.0f);
    return;
  }

  if (distance <= GreetDistance)
  {
    LookAt(horse, caller.position);
    call.stepEndTime = _time + 1.0;
    call.step = CallStep::Greet;
    return;
  }

  if (call.pathCount <= CallPathCountMax)
  {
    call.step = CallStep::FindPath;
    return;
  }

  // The horse can't get to the caller.
  EndCall(horse);
  PlayState(horse, WayLost, WayLostDuration);
  horse.activeTime = _time + WayLostDuration;
}

void RanchHerd::EndCall(Horse& horse)
{
  SendEvent(MissionEvent::EVENT_NPC_FOLLOWING_END, horse.oid, horse.call.callerOid);
  StopGaze(horse);
  SetSpeed(horse, GetDefaultSpeed(horse));
  BecomeFree(horse);
}

void RanchHerd::TickLeaving(Horse& horse)
{
  if (not horse.path.empty())
  {
    if (not horse.traits.isFoal && GetRemainingDistance(horse) < LeaveSlowDistance)
      SetSpeed(horse, LeaveSlowSpeed);
    return;
  }

  switch (horse.leaveStep)
  {
    case LeaveStep::Walk:
      horse.leaveStep = LeaveStep::Farewell;
      horse.activeTime = _time + LeaveDelay;
      break;
    case LeaveStep::Farewell:
      horse.leaveStep = LeaveStep::Vanish;
      if (const auto* owner = FindOwner())
        LookAt(horse, owner->position);
      if (not horse.traits.isFoal)
      {
        SetState(horse, WayLost);
        horse.activeTime = _time + FarewellDuration;
      }
      break;
    case LeaveStep::Vanish:
      horse.leaveStep = LeaveStep::Gone;
      SendEvent(MissionEvent::EVENT_SCRIPT, HorseLeaveRanchEvent, horse.oid);
      _commands.emplace_back(protocol::AcCmdRCMobDead{.mobOid = horse.oid});
      break;
    case LeaveStep::Gone:
      break;
  }
}

void RanchHerd::StartPath(Horse& horse, std::vector<Point> path)
{
  StopGaze(horse);
  horse.path = std::move(path);
  horse.hasArrived = true;
  horse.biteCount = 0;
  horse.isEating = false;
  horse.displeasedTime.reset();
  horse.idleStateTime.reset();
  SendMove(horse);
}

void RanchHerd::StopWalking(Horse& horse)
{
  if (horse.path.empty())
    return;

  horse.path.clear();
  _commands.emplace_back(protocol::AcCmdRCMobStop{
    .mobOid = horse.oid,
    .position = ToPosition(horse.position)});
}

void RanchHerd::SetSpeed(Horse& horse, float speed)
{
  if (horse.traits.isInjured && not horse.traits.isFoal)
    speed = std::min(speed, InjuredSpeed);
  if (horse.speed == speed)
    return;

  horse.speed = speed;
  // The client starts the walking animation along with the speed,
  // so a standing horse gets the speed only once it moves.
  if (not horse.path.empty())
    SendMove(horse);
}

void RanchHerd::SetState(Horse& horse, const uint32_t state)
{
  horse.isEating = false;
  horse.idleStateTime.reset();
  // A walking horse can't do anything else, and foals have different states.
  if (not horse.path.empty() || (horse.traits.isFoal && state != GrazeIdle))
    return;

  _commands.emplace_back(protocol::AcCmdRCMobSetState{
    .mobOid = horse.oid,
    .state = state});
}

void RanchHerd::PlayState(Horse& horse, const uint32_t state, const double duration)
{
  SetState(horse, state);
  horse.idleStateTime = _time + duration;
}

void RanchHerd::LookAt(Horse& horse, const Point point)
{
  horse.direction = GetDirection(horse.position, point);
  _commands.emplace_back(protocol::AcCmdRCMobLookAt{
    .mobOid = horse.oid,
    .position = ToPosition(point)});
}

void RanchHerd::StartGaze(Horse& horse, const tracker::Oid targetOid, const double duration)
{
  horse.gazeOid = targetOid;
  horse.gazeEndTime = _time + duration;
  _commands.emplace_back(protocol::AcCmdRCMobGazeAt{
    .mobOid = horse.oid,
    .targetOid = targetOid,
    .gazeType = GazeFavor});
}

void RanchHerd::StopGaze(Horse& horse)
{
  if (horse.gazeOid == tracker::InvalidEntityOid)
    return;

  horse.gazeOid = tracker::InvalidEntityOid;
  _commands.emplace_back(protocol::AcCmdRCMobGazeAt{
    .mobOid = horse.oid,
    .targetOid = tracker::InvalidEntityOid,
    .gazeType = GazeNone});
}

void RanchHerd::SendMove(Horse& horse)
{
  if (horse.speed != horse.sentSpeed)
  {
    horse.sentSpeed = horse.speed;
    _commands.emplace_back(protocol::AcCmdRCMobSetVelocity{
      .mobOid = horse.oid,
      .velocity = horse.speed});
  }

  _commands.emplace_back(protocol::AcCmdRCMobMove{
    .mobOid = horse.oid,
    .position = ToPosition(horse.path.front())});
}

void RanchHerd::SendEvent(
  const MissionEvent event,
  const uint32_t value1,
  const uint32_t value2)
{
  _commands.emplace_back(protocol::AcCmdRCMissionEvent{
    .event = event,
    .val1 = value1,
    .val2 = value2});
}

float RanchHerd::GetDefaultSpeed(const Horse& horse)
{
  if (horse.traits.isFoal)
    return FoalSpeed;

  float speed = DefaultSpeed;
  if (horse.groupAction == MountGroupAction::Busy)
    speed += BusyBonusSpeed;
  else if (horse.groupAction == MountGroupAction::Excited)
    speed += ExcitedBonusSpeed;
  else if (horse.groupAction == MountGroupAction::Parade)
    speed += ParadeBonusSpeed;

  return horse.traits.isInjured ? std::min(speed, InjuredSpeed) : speed;
}

float RanchHerd::GetRemainingDistance(const Horse& horse)
{
  return GetPathLength(horse.position, horse.path);
}

bool RanchHerd::IsAllowed(const Horse& horse, const Point point)
{
  // The other group actions take the horses out of the paddock.
  const bool staysInPaddock = horse.traits.isFoal
    || horse.groupAction == MountGroupAction::Normal;
  return staysInPaddock
    ? RanchGround::IsInPaddock(point)
    : RanchGround::IsWalkable(point);
}

const std::pair<const data::Uid, RanchHerd::Horse>* RanchHerd::FindLeader(const Horse& horse) const
{
  const std::pair<const data::Uid, Horse>* leader = nullptr;
  for (const auto& entry : _horses)
  {
    const auto& other = entry.second;
    if (other.traits.isFoal
      || other.activity == Activity::Leaving
      || (not horse.traits.isFoal && other.groupAction != horse.groupAction))
    {
      continue;
    }

    if (not leader || other.traits.level > leader->second.traits.level)
      leader = &entry;
  }

  return leader;
}

const std::pair<const data::Uid, RanchHerd::Horse>* RanchHerd::FindNearbyHorse(
  const data::Uid horseUid,
  const Horse& horse,
  const Point point,
  const float distance) const
{
  const std::pair<const data::Uid, Horse>* nearestHorse = nullptr;
  float nearestDistance = distance;

  for (const auto& entry : _horses)
  {
    if (entry.first == horseUid || entry.first == horse.pairUid)
      continue;

    const float otherDistance = RanchGround::GetDistance(point, entry.second.position);
    if (otherDistance < nearestDistance)
    {
      nearestHorse = &entry;
      nearestDistance = otherDistance;
    }
  }

  return nearestHorse;
}

bool RanchHerd::IsOccupied(
  const data::Uid horseUid,
  const data::Uid pairUid,
  const Point point,
  const float distance) const
{
  return std::ranges::any_of(
    _horses,
    [horseUid, pairUid, point, distance](const auto& entry)
    {
      const auto& [otherUid, other] = entry;
      const Point otherPoint = other.path.empty() ? other.position : other.path.back();
      return otherUid != horseUid
        && otherUid != pairUid
        && RanchGround::GetDistance(point, otherPoint) < distance;
    });
}

const RanchHerd::Player* RanchHerd::FindNearestPlayer(const Point point) const
{
  const Player* nearestPlayer = nullptr;
  for (const auto& player : _players | std::views::values)
  {
    if (not nearestPlayer
      || RanchGround::GetDistance(point, player.position)
        < RanchGround::GetDistance(point, nearestPlayer->position))
    {
      nearestPlayer = &player;
    }
  }

  return nearestPlayer;
}

const RanchHerd::Player* RanchHerd::FindPlayer(const tracker::Oid oid) const
{
  for (const auto& player : _players | std::views::values)
  {
    if (player.oid == oid)
      return &player;
  }

  return nullptr;
}

const RanchHerd::Player* RanchHerd::FindOwner() const
{
  for (const auto& player : _players | std::views::values)
  {
    if (player.isOwner)
      return &player;
  }

  return nullptr;
}

bool RanchHerd::IsThreatening(const Player& player) const
{
  if (std::chrono::duration<float>(_lastTickTime - player.updateTime).count() > PlayerStaleTime)
    return false;

  return player.isLeaping || player.speed > ThreateningSpeed;
}

std::vector<RanchHerd::Command> RanchHerd::GetPlacementCommands(const Horse& horse)
{
  std::vector<Command> commands{
    protocol::AcCmdRCMobResetPos{
      .mobOid = horse.oid,
      .position = ToPosition(horse.position)},
    protocol::AcCmdRCMobSetVelocity{
      .mobOid = horse.oid,
      .velocity = horse.sentSpeed}};

  // Setting the velocity starts the walking animation, so the horse always needs one of these.
  if (horse.path.empty())
  {
    commands.emplace_back(protocol::AcCmdRCMobLookAt{
      .mobOid = horse.oid,
      .position = ToPosition({
        .x = horse.position.x + horse.direction.x * LookDistance,
        .z = horse.position.z + horse.direction.z * LookDistance})});
    commands.emplace_back(protocol::AcCmdRCMobSetState{
      .mobOid = horse.oid,
      .state = horse.isEating ? EatFood : GrazeIdle});
  }
  else
  {
    commands.emplace_back(protocol::AcCmdRCMobMove{
      .mobOid = horse.oid,
      .position = ToPosition(horse.path.front())});
  }

  if (horse.gazeOid != tracker::InvalidEntityOid)
  {
    commands.emplace_back(protocol::AcCmdRCMobGazeAt{
      .mobOid = horse.oid,
      .targetOid = horse.gazeOid,
      .gazeType = GazeFavor});
  }

  return commands;
}

std::optional<RanchHerd::Point> RanchHerd::RollPoint(
  const Horse& horse,
  const Point center,
  const float spread)
{
  for (uint32_t attempt = 0; attempt < AttemptCount; ++attempt)
  {
    const Point point{
      .x = center.x + RollFloat(-spread, spread),
      .z = center.z + RollFloat(-spread, spread)};
    if (IsAllowed(horse, point))
      return point;
  }

  const auto point = RanchGround::FindNearestWalkablePoint(center, PointGroundDistance);
  return point && IsAllowed(horse, *point) ? point : std::nullopt;
}

float RanchHerd::RollFloat(const float min, const float max)
{
  return min < max ? std::uniform_real_distribution<float>(min, max)(_randomEngine) : min;
}

bool RanchHerd::RollChance(const float chance)
{
  return RollFloat(0.0f, 1.0f) < chance;
}

} // namespace server
