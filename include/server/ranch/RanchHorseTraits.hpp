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

#ifndef RANCHHORSETRAITS_HPP
#define RANCHHORSETRAITS_HPP

#include <libserver/data/DataDefinitions.hpp>
#include <libserver/registry/HorseRegistry.hpp>

#include <cstdint>
#include <map>

namespace server
{

//! What a herd does under a group force, as `MountGroupAction` of the game client.
enum class MountGroupAction : uint32_t
{
  //! The horses stay together in the paddock.
  Normal = 0,
  //! The horses graze a lot.
  Greedy = 1,
  //! The horses rest less, and run to another place all at once.
  Busy = 2,
  //! The horses keep a distance from each other.
  Individual = 3,
  //! The horses walk around the ranch without a rest.
  Excited = 4,
  //! The horses stay on the outskirts and barely move.
  Gloomy = 5,
  //! The horses stay in pairs.
  Pairing = 6,
  Tired = 7,
  //! The horses trot around the ranch behind the leader.
  Parade = 8
};

//! How a horse feels, from `logic_ranch_config.lua` of the game client.
enum class HorseFeeling : uint32_t
{
  VeryBad = 1,
  Bad = 2,
  Normal = 3,
  Good = 4,
  VeryGood = 5
};

//! What the behaviour of a horse on the ranch depends on.
struct RanchHorseTraits
{
  bool isFoal{false};
  //! Whether the horse has a name. A foal does not move until it gets one.
  bool isNamed{true};
  bool isInjured{false};
  //! The horse with the highest level leads the herd.
  uint32_t level{};
  //! Friendliness, from 0 to 1000.
  uint32_t friendliness{};
  //! How the horse reacts to a call.
  //! 1 - ignores it, 2 - looks at the caller, 3 - comes to the caller.
  uint32_t friendlinessStep{1};
  HorseFeeling feeling{HorseFeeling::Normal};
  MountGroupAction groupAction{MountGroupAction::Normal};
};

//! Amount of horses with each of the tendencies.
using TendencyCounts = std::map<uint32_t, uint32_t>;

//! Returns whether there are enough horses with the required tendencies for the group force.
[[nodiscard]] bool IsGroupForceAvailable(
  const registry::GroupForce& groupForce,
  const TendencyCounts& tendencyCounts);

//! Returns whether the group force affects horses with the tendency.
[[nodiscard]] bool IsAffectedByGroupForce(
  const registry::GroupForce& groupForce,
  uint32_t tendency);

//! Builds the traits of a horse.
//! @param horse The horse.
//! @param groupForce The group force which affects the horse, or `nullptr` if there is none.
[[nodiscard]] RanchHorseTraits BuildRanchHorseTraits(
  const data::Horse& horse,
  const registry::GroupForce* groupForce);

} // namespace server

#endif // RANCHHORSETRAITS_HPP
