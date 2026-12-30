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

#include "server/ranch/RanchGround.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace server
{

namespace
{

//! A round place on the ranch, without anything in the way.
struct Place
{
  RanchGround::Point center{};
  float radius{};
  //! Height of the ground.
  float height{};
  //! Whether the place is in the paddock next to the stable.
  bool isInPaddock{false};
};

//! Places where the horses can walk. A horse gets from one place to another where they overlap,
//! so every place has to overlap with another one.
//! They keep a distance from the fences, buildings and trees of ranch_00.abin and ranch_w.abin.
constexpr std::array Places{
  Place{{8.3f, -44.6f}, 11.0f, -0.1f, true},
  Place{{-7.7f, -36.6f}, 9.3f, -0.1f, true},
  Place{{-4.7f, -25.6f}, 6.9f, -0.2f, true},
  Place{{14.3f, -51.6f}, 5.8f, -0.1f, true},
  Place{{-11.6f, -22.7f}, 1.9f, -0.2f},
  Place{{-13.1f, -21.5f}, 0.6f, -0.2f},
  Place{{-13.4f, -20.9f}, 0.6f, -0.2f},
  Place{{-14.6f, -19.7f}, 1.7f, -0.2f},
  Place{{-20.0f, -13.1f}, 8.4f, -0.3f},
  Place{{-27.7f, -12.6f}, 11.9f, 0.3f},
  Place{{-37.2f, -19.1f}, 7.4f, 0.2f},
  Place{{-39.7f, -27.6f}, 7.7f, 0.2f},
  Place{{-29.2f, -23.6f}, 4.9f, -0.1f},
  Place{{-47.2f, -29.1f}, 2.8f, 0.5f},
  Place{{-50.2f, -32.1f}, 2.0f, 0.8f},
  Place{{-54.2f, -34.1f}, 3.6f, 1.2f},
  Place{{-60.2f, -35.1f}, 3.4f, 2.0f},
  Place{{-33.2f, -43.1f}, 9.4f, 0.0f},
  Place{{-30.7f, -49.6f}, 10.4f, 0.0f},
  Place{{-15.7f, -59.6f}, 8.2f, -0.3f},
  Place{{-1.7f, -66.6f}, 8.0f, -0.4f},
  Place{{16.3f, -71.6f}, 11.0f, -0.4f},
  Place{{19.3f, -60.6f}, 4.8f, -0.1f},
  Place{{29.3f, -68.6f}, 5.8f, -0.4f},
  Place{{37.8f, -39.1f}, 5.0f, 5.8f},
  Place{{36.8f, -31.1f}, 5.3f, 5.3f},
  Place{{35.8f, -23.1f}, 3.2f, 4.2f},
  Place{{35.8f, -18.1f}, 2.5f, 3.0f},
  Place{{35.8f, -13.1f}, 2.8f, 1.5f},
  Place{{34.8f, -5.1f}, 5.4f, 0.0f},
  Place{{26.3f, 7.4f}, 10.9f, -0.4f},
  Place{{14.9f, 4.5f}, 9.3f, -0.4f},
  Place{{8.3f, -0.6f}, 8.9f, -0.4f},
  Place{{45.3f, 7.4f}, 9.8f, -0.2f},
  Place{{48.3f, 5.4f}, 11.9f, -0.2f},
  Place{{56.8f, 15.9f}, 10.6f, -0.4f},
  Place{{60.3f, 25.4f}, 13.8f, 0.0f},
  Place{{48.8f, 31.3f}, 8.2f, -0.4f},
  Place{{39.3f, 32.4f}, 8.4f, 0.0f},
  Place{{82.3f, 20.4f}, 14.7f, 0.3f},
  Place{{95.3f, 4.4f}, 9.6f, 1.0f},
  Place{{91.8f, 33.9f}, 3.6f, 1.1f},
  Place{{93.9f, 36.4f}, 2.5f, 1.5f},
  Place{{95.8f, 38.9f}, 2.8f, 1.8f},
  Place{{102.8f, 42.9f}, 6.6f, 2.8f},
  Place{{109.8f, 39.9f}, 3.5f, 2.3f},
  Place{{67.3f, 1.4f}, 8.8f, -0.2f},
  Place{{70.3f, -6.1f}, 7.5f, -0.2f},
  Place{{85.3f, -10.6f}, 8.6f, 0.3f},
  Place{{88.8f, -25.1f}, 11.0f, 0.3f},
  Place{{80.8f, -39.1f}, 7.3f, 0.5f},
  Place{{74.8f, -49.1f}, 8.1f, 0.6f},
  Place{{22.3f, 37.4f}, 10.3f, -0.1f},
  Place{{25.8f, 49.9f}, 9.1f, 0.2f},
  Place{{18.1f, 25.4f}, 3.6f, -0.4f},
  Place{{13.8f, 22.4f}, 1.8f, -0.6f},
  Place{{10.8f, 21.9f}, 2.3f, -0.6f},
  Place{{2.8f, 22.9f}, 6.5f, -0.4f},
  Place{{-2.2f, 18.9f}, 6.4f, -0.2f},
  Place{{-7.4f, 21.5f}, 2.8f, -0.1f},
  Place{{-5.2f, 12.9f}, 3.4f, -0.2f},
  Place{{-6.2f, 3.9f}, 6.2f, -0.2f},
  Place{{-8.7f, -4.6f}, 9.3f, -0.2f},
  Place{{-11.2f, 8.9f}, 3.3f, -0.2f},
  Place{{-17.2f, 11.9f}, 5.3f, 0.0f},
  Place{{-32.2f, 26.9f}, 5.0f, 0.2f},
  Place{{-42.2f, 21.9f}, 7.5f, 1.0f},
  Place{{-49.2f, 28.9f}, 4.9f, 1.5f},
  Place{{-57.2f, 33.9f}, 5.7f, 2.1f},
  Place{{-38.2f, 13.9f}, 2.5f, 1.1f},
  Place{{-39.2f, 9.9f}, 2.0f, 1.2f},
  Place{{-42.2f, 6.9f}, 2.8f, 1.1f},
  Place{{-43.2f, 1.9f}, 3.3f, 1.0f},
  Place{{-41.2f, -5.1f}, 4.5f, 1.0f},
  Place{{-26.2f, 33.9f}, 4.4f, -0.1f},
  Place{{-20.2f, 33.9f}, 4.2f, 0.0f}};

//! A point where two places overlap.
struct Crossing
{
  RanchGround::Point point{};
  size_t firstPlace{};
  size_t secondPlace{};
};

constexpr float Unreached = std::numeric_limits<float>::max();
constexpr size_t NoCrossing = std::numeric_limits<size_t>::max();

//! The state of a crossing while searching for a path.
struct CrossingNode
{
  //! Distance to the destination.
  float distance{Unreached};
  size_t nextCrossing{NoCrossing};
  bool isVisited{false};
};

bool IsInPlace(const RanchGround::Point point, const Place& place)
{
  return RanchGround::GetDistance(point, place.center) <= place.radius;
}

std::vector<Crossing> FindCrossings()
{
  std::vector<Crossing> crossings;
  for (size_t first = 0; first < Places.size(); ++first)
  {
    for (size_t second = first + 1; second < Places.size(); ++second)
    {
      const auto& a = Places[first];
      const auto& b = Places[second];
      const float distance = RanchGround::GetDistance(a.center, b.center);
      if (distance >= a.radius + b.radius)
        continue;

      // The middle of the overlap, on the line between the centers.
      const float start = std::max(-a.radius, distance - b.radius);
      const float end = std::min(a.radius, distance + b.radius);
      const float progress = distance > 0.0f ? (start + end) / 2.0f / distance : 0.0f;
      crossings.emplace_back(Crossing{
        .point = {
          .x = std::lerp(a.center.x, b.center.x, progress),
          .z = std::lerp(a.center.z, b.center.z, progress)},
        .firstPlace = first,
        .secondPlace = second});
    }
  }

  return crossings;
}

const std::vector<Crossing>& GetCrossings()
{
  static const std::vector<Crossing> Crossings = FindCrossings();
  return Crossings;
}

} // anon namespace

bool RanchGround::IsWalkable(const Point point)
{
  return std::ranges::any_of(Places, [point](const Place& place)
  {
    return IsInPlace(point, place);
  });
}

bool RanchGround::IsLineWalkable(const Point from, const Point to)
{
  // Makes up for rounding at the edges of the places.
  constexpr float Tolerance = 0.01f;

  const float length = GetDistance(from, to);
  if (length <= Tolerance)
    return IsWalkable(from);

  const Point direction{
    .x = (to.x - from.x) / length,
    .z = (to.z - from.z) / length};

  // Go along the line from place to place, always to the one which reaches the farthest.
  float reached = 0.0f;
  while (reached < length - Tolerance)
  {
    float farthest = reached;
    for (const auto& place : Places)
    {
      const Point toCenter{
        .x = place.center.x - from.x,
        .z = place.center.z - from.z};
      const float middle = toCenter.x * direction.x + toCenter.z * direction.z;
      const float sideways = toCenter.x * direction.z - toCenter.z * direction.x;
      const float halfSquared = place.radius * place.radius - sideways * sideways;
      if (halfSquared < 0.0f)
        continue;

      const float half = std::sqrt(halfSquared);
      if (middle - half <= reached + Tolerance)
        farthest = std::max(farthest, middle + half);
    }

    if (farthest <= reached + Tolerance / 10.0f)
      return false;
    reached = farthest;
  }

  return true;
}

bool RanchGround::IsInPaddock(const Point point)
{
  return std::ranges::any_of(Places, [point](const Place& place)
  {
    return place.isInPaddock && IsInPlace(point, place);
  });
}

std::optional<RanchGround::Point> RanchGround::FindNearestWalkablePoint(
  const Point point,
  const float maxDistance)
{
  // Stay a little inside of the place, so that the point is not lost to rounding.
  constexpr float EdgeDistance = 0.05f;

  if (IsWalkable(point))
    return point;

  std::optional<Point> nearestPoint;
  float nearestDistance = maxDistance;
  for (const auto& place : Places)
  {
    const float centerDistance = GetDistance(point, place.center);
    const float distance = centerDistance - place.radius + EdgeDistance;
    if (distance > nearestDistance)
      continue;

    const float progress = distance / centerDistance;
    nearestPoint = Point{
      .x = std::lerp(point.x, place.center.x, progress),
      .z = std::lerp(point.z, place.center.z, progress)};
    nearestDistance = distance;
  }

  return nearestPoint;
}

float RanchGround::GetHeight(const Point point)
{
  // Blend the heights of the places, so that there are no steps between them.
  float height = 0.0f;
  float totalWeight = 0.0f;
  for (const auto& place : Places)
  {
    const float weight = place.radius - GetDistance(point, place.center);
    if (weight <= 0.0f)
      continue;

    height += place.height * weight;
    totalWeight += weight;
  }

  return totalWeight > 0.0f ? height / totalWeight : 0.0f;
}

float RanchGround::GetDistance(const Point a, const Point b)
{
  return std::hypot(b.x - a.x, b.z - a.z);
}

std::vector<RanchGround::Point> RanchGround::FindPath(
  const Point origin,
  const Point destination)
{
  if (not IsWalkable(origin) || not IsWalkable(destination))
    return {};

  if (IsLineWalkable(origin, destination))
    return {destination};

  // Search for the shortest way through the crossings (Dijkstra), starting at the destination.
  const auto& crossings = GetCrossings();
  std::vector<CrossingNode> nodes(crossings.size());

  const auto isCrossingOf = [](const Crossing& crossing, const Point point)
  {
    return IsInPlace(point, Places[crossing.firstPlace])
      || IsInPlace(point, Places[crossing.secondPlace]);
  };

  for (size_t index = 0; index < crossings.size(); ++index)
  {
    if (isCrossingOf(crossings[index], destination))
      nodes[index].distance = GetDistance(crossings[index].point, destination);
  }

  while (true)
  {
    size_t current = NoCrossing;
    for (size_t index = 0; index < nodes.size(); ++index)
    {
      const auto& node = nodes[index];
      if (not node.isVisited
        && node.distance < Unreached
        && (current == NoCrossing || node.distance < nodes[current].distance))
      {
        current = index;
      }
    }
    if (current == NoCrossing)
      break;

    nodes[current].isVisited = true;
    const auto& crossing = crossings[current];
    for (size_t index = 0; index < crossings.size(); ++index)
    {
      const auto& other = crossings[index];
      const bool sharesPlace = other.firstPlace == crossing.firstPlace
        || other.firstPlace == crossing.secondPlace
        || other.secondPlace == crossing.firstPlace
        || other.secondPlace == crossing.secondPlace;
      const float distance = nodes[current].distance
        + GetDistance(crossing.point, other.point);
      if (sharesPlace && distance < nodes[index].distance)
      {
        nodes[index].distance = distance;
        nodes[index].nextCrossing = current;
      }
    }
  }

  size_t firstCrossing = NoCrossing;
  float shortestDistance = Unreached;
  for (size_t index = 0; index < crossings.size(); ++index)
  {
    if (nodes[index].distance == Unreached || not isCrossingOf(crossings[index], origin))
      continue;

    const float distance = nodes[index].distance
      + GetDistance(origin, crossings[index].point);
    if (distance < shortestDistance)
    {
      firstCrossing = index;
      shortestDistance = distance;
    }
  }
  if (firstCrossing == NoCrossing)
    return {};

  std::vector<Point> way;
  for (size_t index = firstCrossing; index != NoCrossing; index = nodes[index].nextCrossing)
  {
    way.push_back(crossings[index].point);
  }
  way.push_back(destination);

  // Keep only the points where the path has to turn.
  std::vector<Point> path;
  Point corner = origin;
  for (size_t index = 1; index < way.size(); ++index)
  {
    if (IsLineWalkable(corner, way[index]))
      continue;

    corner = way[index - 1];
    path.push_back(corner);
  }
  path.push_back(destination);

  return path;
}

} // namespace server
