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

#include "server/ranch/RanchHorseTraits.hpp"

#include "server/system/HorseSystem.hpp"

#include <algorithm>
#include <array>

namespace server
{

namespace
{

constexpr uint32_t MaxStopAmendsPoint = 1000;

//! Returns the points which a condition adds to the feeling of the horse.
//! @param value Value of the condition.
//! @param thresholds Values from which the condition is in the second and the third step.
//! @param points Points for each of the steps.
int32_t GetFeelingPoints(
  const uint32_t value,
  const std::array<uint32_t, 2> thresholds,
  const std::array<int32_t, 3> points)
{
  if (value >= thresholds[1])
    return points[2];
  if (value >= thresholds[0])
    return points[1];
  return points[0];
}

//! Based on `RanchHorseConfig.GetFeelingLevel` of `logic_ranch_config.lua`.
HorseFeeling GetFeeling(
  const data::Horse& horse,
  const std::array<uint32_t, 2> friendlinessThresholds)
{
  constexpr std::array<uint32_t, 2> StaminaThresholds{1333, 2666};
  constexpr std::array<uint32_t, 2> DefaultThresholds{333, 666};
  constexpr std::array<int32_t, 3> DirtinessPoints{2, 1, 0};
  constexpr int32_t InjuryPoints = -20;
  constexpr int32_t StopAmendsPoints = -10;

  const auto& condition = horse.mountCondition;

  int32_t points = GetFeelingPoints(condition.stamina(), StaminaThresholds, {0, 3, 4})
    + GetFeelingPoints(condition.plenitude(), DefaultThresholds, {0, 2, 3})
    + GetFeelingPoints(condition.friendliness(), friendlinessThresholds, {0, 1, 2})
    + GetFeelingPoints(condition.bodyDirtiness(), DefaultThresholds, DirtinessPoints)
    + GetFeelingPoints(condition.maneDirtiness(), DefaultThresholds, DirtinessPoints)
    + GetFeelingPoints(condition.tailDirtiness(), DefaultThresholds, DirtinessPoints);
  if (condition.injury() != 0)
    points += InjuryPoints;
  if (condition.stopAmendsPoint() == MaxStopAmendsPoint)
    points += StopAmendsPoints;

  if (points >= 13)
    return HorseFeeling::VeryGood;
  if (points >= 10)
    return HorseFeeling::Good;
  if (points >= 7)
    return HorseFeeling::Normal;
  if (points >= 4)
    return HorseFeeling::Bad;
  return HorseFeeling::VeryBad;
}

} // anon namespace

bool IsGroupForceAvailable(
  const registry::GroupForce& groupForce,
  const TendencyCounts& tendencyCounts)
{
  return std::ranges::all_of(
    groupForce.conditions,
    [&tendencyCounts](const registry::GroupForceCondition& condition)
    {
      const auto countIter = tendencyCounts.find(static_cast<uint32_t>(condition.tendency));
      return countIter != tendencyCounts.cend()
        && countIter->second >= static_cast<uint32_t>(condition.count);
    });
}

bool IsAffectedByGroupForce(
  const registry::GroupForce& groupForce,
  const uint32_t tendency)
{
  return groupForce.affectToAll || std::ranges::any_of(
    groupForce.conditions,
    [tendency](const registry::GroupForceCondition& condition)
    {
      return static_cast<uint32_t>(condition.tendency) == tendency;
    });
}

RanchHorseTraits BuildRanchHorseTraits(
  const data::Horse& horse,
  const registry::GroupForce* const groupForce)
{
  // From the `CareAmendsList` table of the game client.
  constexpr uint32_t LookWhenCalledPriority = 1;
  constexpr uint32_t ComeWhenCalledPriority = 4;

  const std::array<uint32_t, 2> friendlinessThresholds{
    HorseSystem::CalculateFriendlinessCharmThreshold(
      horse.uid(), HorseSystem::CareAmendsCategory::FriendlyPoint, LookWhenCalledPriority),
    HorseSystem::CalculateFriendlinessCharmThreshold(
      horse.uid(), HorseSystem::CareAmendsCategory::FriendlyPoint, ComeWhenCalledPriority)};

  RanchHorseTraits traits{
    .isFoal = horse.type() == data::Horse::Type::Foal,
    .isNamed = not horse.name().empty(),
    .isInjured = horse.mountCondition.injury() != 0,
    .level = horse.grade(),
    .friendliness = horse.mountCondition.friendliness(),
    .feeling = GetFeeling(horse, friendlinessThresholds),
    .groupAction = groupForce
      ? static_cast<MountGroupAction>(groupForce->action)
      : MountGroupAction::Normal};

  // A neglected horse does not react to its owner.
  if (horse.mountCondition.stopAmendsPoint() != MaxStopAmendsPoint)
  {
    if (traits.friendliness >= friendlinessThresholds[1])
      traits.friendlinessStep = 3;
    else if (traits.friendliness >= friendlinessThresholds[0])
      traits.friendlinessStep = 2;
  }

  return traits;
}

} // namespace server
