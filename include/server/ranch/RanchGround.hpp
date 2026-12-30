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

#ifndef RANCHGROUND_HPP
#define RANCHGROUND_HPP

#include <optional>
#include <vector>

namespace server
{

//! The ground of the ranch on which the idle horses can walk.
//! The game client moves a horse to its destination in a straight line,
//! so finding the way around buildings and fences is up to the server.
//!
//! The positions are relative to the first point of the `start_point` node in ranch_00.abin,
//! which is at (-31.313, 0.250, 15.585). The game client uses them in this way too,
//! so subtract the start point from any position which comes from the map files.
class RanchGround final
{
public:
  //! A point on the ground.
  struct Point
  {
    float x{};
    float z{};
  };

  RanchGround() = delete;

  //! Returns whether a horse can stand on the point.
  [[nodiscard]] static bool IsWalkable(Point point);

  //! Returns whether a horse can walk between the points in a straight line.
  [[nodiscard]] static bool IsLineWalkable(Point from, Point to);

  //! Returns whether the point is in the paddock next to the stable.
  [[nodiscard]] static bool IsInPaddock(Point point);

  //! Finds the walkable point which is the nearest to the point.
  //! @returns The walkable point, or nothing if there is none within the distance.
  [[nodiscard]] static std::optional<Point> FindNearestWalkablePoint(Point point, float maxDistance);

  //! Returns the height of the ground, or 0 if the point is not walkable.
  [[nodiscard]] static float GetHeight(Point point);

  //! Finds a path between two points.
  //! @returns Points to walk to in straight lines, the last of which is the destination.
  //!          Empty if the destination can't be reached.
  [[nodiscard]] static std::vector<Point> FindPath(Point origin, Point destination);

  //! Returns the distance between two points.
  [[nodiscard]] static float GetDistance(Point a, Point b);
};

} // namespace server

#endif // RANCHGROUND_HPP
