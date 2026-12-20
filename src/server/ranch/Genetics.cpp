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

#include "server/ranch/Genetics.hpp"
#include "server/ServerInstance.hpp"

#include <libserver/util/Util.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include <spdlog/spdlog.h>

namespace server
{

namespace
{

//! Inheritance roll order shared by every trait:
//! mare 10%, stallion 10%, each of the four grandparents 5%, otherwise random.
constexpr int kMareChance = 10;
constexpr int kStallionChance = 20;
constexpr int kGrandparentStep = 5;

//! Stallion breeding count is capped here before it feeds the pregnancy/coat bonus.
constexpr uint32_t kMaxPregnancyChance = 30;

//! Foal stats whose parent average is at or below this are inherited point by point
//! and are the only stats a mutation can land on.
constexpr uint32_t kLowStatThreshold = 2;
//! Chance for each stray point on a parent's low stat to be passed down to the foal.
constexpr int kStrayPointInheritChance = 20;
//! Chance of the first mutation point, then of each further point, up to the max.
constexpr int kMutationChance = 67;
constexpr int kExtraMutationChance = 25;
constexpr uint32_t kMaxMutationPoints = 3;

//! Picks one value weighted by its parallel weight, or returns the fallback when empty.
template <typename T, typename W>
T PickWeighted(
  std::mt19937& engine,
  const std::vector<T>& values,
  const std::vector<W>& weights,
  const T fallback)
{
  if (values.empty())
    return fallback;
  std::discrete_distribution<size_t> dist(weights.begin(), weights.end());
  return values[dist(engine)];
}

} // namespace

Genetics::Genetics(ServerInstance& serverInstance)
  : _serverInstance(serverInstance)
{
}

int Genetics::RollPercent()
{
  return std::uniform_int_distribution<int>(0, 99)(server::util::GetRandomEngine());
}

uint32_t Genetics::RollTendency()
{
  const auto& horseRegistry = _serverInstance.GetHorseRegistry();

  std::vector<int32_t> weights;
  std::vector<uint32_t> tendencies;
  for (uint32_t tendency = 1; tendency <= 6; ++tendency)
  {
    if (const auto* ratio = horseRegistry.GetTendencyRatio(tendency); ratio && ratio->breedingRatio > 0)
    {
      weights.push_back(ratio->breedingRatio);
      tendencies.push_back(tendency);
    }
  }

  return PickWeighted(server::util::GetRandomEngine(), tendencies, weights, uint32_t{1});
}

uint32_t Genetics::RollEmblem()
{
  const auto& horseRegistry = _serverInstance.GetHorseRegistry();

  // Pick a rarity tier weighted by its ratio (emblems.yaml -> emblemRatios).
  std::vector<uint32_t> tiers;
  std::vector<int32_t> ratios;
  for (const auto& ratio : horseRegistry.GetEmblemRatios())
  {
    if (ratio.ratio > 0)
    {
      tiers.push_back(ratio.odds);
      ratios.push_back(ratio.ratio);
    }
  }
  const uint32_t tier = PickWeighted(server::util::GetRandomEngine(), tiers, ratios, uint32_t{1});

  // Pick a uniform emblem within the chosen tier.
  const std::vector<uint32_t> emblems = horseRegistry.GetEmblemsByOdds(tier);
  if (emblems.empty())
    return 1;
  return emblems[std::uniform_int_distribution<size_t>(0, emblems.size() - 1)(server::util::GetRandomEngine())];
}

bool Genetics::IsAncestryResident(const data::Uid mareUid, const data::Uid stallionUid)
{
  auto& dataDirector = _serverInstance.GetDataDirector();

  bool resident = true;
  const auto touch = [&](const data::Uid horseUid)
  {
    if (horseUid == data::InvalidUid)
      return;
    if (not dataDirector.GetHorse(horseUid))
      resident = false;
  };

  touch(mareUid);
  touch(stallionUid);

  const Ancestry ancestry = BuildAncestry(mareUid, stallionUid);
  for (const data::Uid grandparentUid : ancestry.grandparents)
    touch(grandparentUid);

  return resident;
}

uint32_t Genetics::RecalculateLineage(const data::Uid horseUid)
{
  const auto record = _serverInstance.GetDataDirector().GetHorse(horseUid);
  if (not record)
    return 0;

  data::Tid skinTid = 0;
  data::Horse::Ancestors parents{};
  record.Immutable([&skinTid, &parents](const data::Horse& horse)
  {
    skinTid = horse.parts.skinTid();
    parents = horse.ancestors;
  });

  // Queue whatever part of the tree is still missing, so a later call scores higher.
  static_cast<void>(IsAncestryResident(parents.mother, parents.father));

  return CalculateLineage(skinTid, parents.mother, parents.father);
}

void Genetics::CreateFoal(
  data::Horse& foal,
  const data::Uid mareUid,
  const data::Uid stallionUid,
  const uint32_t gradeBonus)
{
  // The parent attributes the calculations need, read once per parent.
  struct ParentInfo
  {
    data::Tid tid{0};
    uint8_t grade{0};
    uint32_t combo{0};
    uint32_t breedingCount{0};
    data::Horse::Stats stats{};
    data::Horse::Appearance appearance{};
  };

  const auto readParent = [this](data::Uid horseUid) -> ParentInfo
  {
    ParentInfo info;
    if (const auto record = _serverInstance.GetDataDirector().GetHorse(horseUid))
    {
      record.Immutable([&info](const data::Horse& horse)
      {
        info.tid = 28000;
        info.grade = static_cast<uint8_t>(horse.grade());
        info.combo = horse.breedingCombo();
        info.breedingCount = horse.breedingCount();
        info.stats = {
          horse.stats.agility(), horse.stats.courage(), horse.stats.rush(),
          horse.stats.endurance(), horse.stats.ambition()};
        info.appearance = {
          horse.appearance.scale(), horse.appearance.legLength(), horse.appearance.legVolume(),
          horse.appearance.bodyLength(), horse.appearance.bodyVolume()};
      });
    }
    return info;
  };

  const ParentInfo mare = readParent(mareUid);
  const ParentInfo stallion = readParent(stallionUid);

  // Newborn administrative defaults.
  const auto now = data::Clock::now();

  foal.name() = std::string{}; // Empty until the player names it.
  foal.type() = data::Horse::Type::Foal;
  foal.dateOfBirth() = now;
  foal.clazz() = 1;
  foal.clazzProgress() = 0;
  foal.growthPoints() = 0;
  foal.mountCondition.stamina() = 4000;
  foal.mountCondition.boredom() = HorseSystem::MaxBoredom;
  foal.mountCondition.lastDailyCareTick() = now;

  foal.tid() = mare.tid; // Foal uses the mare's breed/TID.
  foal.tendency() = RollTendency();
  foal.emblemUid() = RollEmblem();

  const auto childGradeLimit = static_cast<uint32_t>(
    _serverInstance.GetBreedingRegistry().GetBreedingParams().childGradeLimit);
  const auto targetGrade = static_cast<uint8_t>(
    std::min(CalculateFoalGrade(mare.grade, stallion.grade) + gradeBonus, childGradeLimit));

  const auto stats = CalculateFoalStats(mare.stats, stallion.stats, targetGrade);
  foal.stats.agility() = stats.agility();
  foal.stats.courage() = stats.courage();
  foal.stats.rush() = stats.rush();
  foal.stats.endurance() = stats.endurance();
  foal.stats.ambition() = stats.ambition();

  const auto statSum = static_cast<int32_t>(
    stats.agility() + stats.courage() + stats.rush() + stats.endurance() + stats.ambition());
  const auto foalGrade = static_cast<uint8_t>(std::min<uint32_t>(
    _serverInstance.GetHorseRegistry().GetGradeForStatSum(statSum), childGradeLimit));
  foal.grade() = foalGrade;

  // Skin/coat, influenced by the mare's combo and the stallion's pregnancy chance.
  const uint32_t pregnancyChance = std::min(stallion.breedingCount, kMaxPregnancyChance);
  const data::Tid foalSkin = CalculateFoalSkin(
    mareUid, stallionUid, foalGrade, mare.combo, pregnancyChance);
  foal.parts.skinTid() = foalSkin;

  foal.parts.faceTid() = CalculateFoalFace(foalSkin);

  const auto maneTail = CalculateManeTailGenetics(mareUid, stallionUid, foalGrade, foalSkin);
  foal.parts.maneTid() = maneTail.maneTid;
  foal.parts.tailTid() = maneTail.tailTid;

  const auto appearance = CalculateFoalAppearance(mare.appearance, stallion.appearance);
  foal.appearance.scale() = appearance.scale();
  foal.appearance.legLength() = appearance.legLength();
  foal.appearance.legVolume() = appearance.legVolume();
  foal.appearance.bodyLength() = appearance.bodyLength();
  foal.appearance.bodyVolume() = appearance.bodyVolume();

  foal.ancestors.father = stallionUid;
  foal.ancestors.mother = mareUid;
  foal.lineage() = CalculateLineage(foalSkin, mareUid, stallionUid);

  // CalculateFoalPotential already zeroes type/level/value when the foal has no potential.
  const auto potential = CalculateFoalPotential(mareUid, stallionUid, foalSkin, foal.lineage());
  foal.potential.type() = potential.type;
  foal.potential.level() = potential.level;
  foal.potential.value() = potential.value;
  foal.potential.growthType() = potential.growthType;
}

data::Tid Genetics::ReadPart(const data::Uid horseUid, const Part part)
{
  if (horseUid == data::InvalidUid)
    return 0;

  const auto record = _serverInstance.GetDataDirector().GetHorse(horseUid);
  if (not record)
    return 0;

  data::Tid tid = 0;
  record.Immutable([&](const data::Horse& horse)
  {
    switch (part)
    {
      case Part::Skin: tid = horse.parts.skinTid(); break;
      case Part::Mane: tid = horse.parts.maneTid(); break;
      case Part::Tail: tid = horse.parts.tailTid(); break;
    }
  });
  return tid;
}

Genetics::Ancestry Genetics::BuildAncestry(const data::Uid mareUid, const data::Uid stallionUid)
{
  Ancestry ancestry;
  ancestry.mare = mareUid;
  ancestry.stallion = stallionUid;

  // Each parent's own parents become the foal's grandparents.
  const auto readGrandparents = [&](data::Uid parentUid, size_t firstSlot)
  {
    if (parentUid == data::InvalidUid)
      return;

    const auto record = _serverInstance.GetDataDirector().GetHorse(parentUid);
    if (not record)
      return;

    record.Immutable([&](const data::Horse& parent)
    {
      ancestry.grandparents[firstSlot] = parent.ancestors.mother;
      ancestry.grandparents[firstSlot + 1] = parent.ancestors.father;
    });
  };

  readGrandparents(mareUid, 0);     // Maternal grandparents.
  readGrandparents(stallionUid, 2); // Paternal grandparents.
  return ancestry;
}

data::Uid Genetics::RollInheritedDonor(const Ancestry& ancestry)
{
  const int roll = RollPercent();

  if (roll < kMareChance)
    return ancestry.mare;
  if (roll < kStallionChance)
    return ancestry.stallion;

  // Grandparent bands: [20,25), [25,30), [30,35), [35,40). A missing grandparent
  // yields data::InvalidUid, which callers treat as "roll randomly".
  for (size_t i = 0; i < ancestry.grandparents.size(); ++i)
  {
    const int upper = kStallionChance + static_cast<int>(i + 1) * kGrandparentStep;
    if (roll < upper)
      return ancestry.grandparents[i];
  }

  return data::InvalidUid; // Random (60%).
}

int32_t Genetics::GetShapeFromTid(const data::Tid tid, const Part part)
{
  const auto& registry = _serverInstance.GetHorseRegistry();
  return part == Part::Mane ? registry.GetMane(tid).shape : registry.GetTail(tid).shape;
}

void Genetics::ValidateShape(int32_t& shape, const uint8_t foalGrade, const Part part)
{
  const auto& registry = _serverInstance.GetHorseRegistry();
  const auto inheritance = part == Part::Mane
    ? registry.GetManeShapeInheritance()
    : registry.GetTailShapeInheritance();

  bool inheritedIsValid = false;
  std::vector<int32_t> eligibleShapes;
  std::vector<float> eligibleWeights;
  for (const auto& shapeInfo : inheritance)
  {
    if (shapeInfo.minGrade > foalGrade)
      continue;

    eligibleShapes.push_back(shapeInfo.shape);
    eligibleWeights.push_back(shapeInfo.inheritanceRate);
    if (shapeInfo.shape == shape)
      inheritedIsValid = true;
  }

  if (not inheritedIsValid)
    shape = PickWeighted(server::util::GetRandomEngine(), eligibleShapes, eligibleWeights, int32_t{0});
}

int32_t Genetics::InheritShape(const Ancestry& ancestry, const uint8_t foalGrade, const Part part)
{
  const auto& registry = _serverInstance.GetHorseRegistry();
  const bool isMane = (part == Part::Mane);

  if (const data::Uid donor = RollInheritedDonor(ancestry); donor != data::InvalidUid)
  {
    int32_t shape = GetShapeFromTid(ReadPart(donor, part), part);
    ValidateShape(shape, foalGrade, part);
    return shape;
  }

  // No inheritance: weight each grade-eligible shape by its inheritance rate.
  const auto& inheritance = isMane
    ? registry.GetManeShapeInheritance()
    : registry.GetTailShapeInheritance();

  std::vector<int32_t> shapes;
  std::vector<float> weights;
  for (const auto& shapeInfo : inheritance)
  {
    if (shapeInfo.minGrade <= foalGrade)
    {
      shapes.push_back(shapeInfo.shape);
      weights.push_back(shapeInfo.inheritanceRate);
    }
  }

  return PickWeighted(server::util::GetRandomEngine(), shapes, weights, int32_t{0});
}

Genetics::ManeTailResult Genetics::CalculateManeTailGenetics(
  const data::Uid mareUid,
  const data::Uid stallionUid,
  const uint8_t foalGrade,
  const data::Tid foalSkinTid)
{
  ManeTailResult result;

  // Non-const: GetRandomMane/Tail advance the registry's RNG.
  auto& registry = _serverInstance.GetHorseRegistry();
  const Ancestry ancestry = BuildAncestry(mareUid, stallionUid);

  // The coat fixes which colour group the mane and tail belong to.
  const int32_t colorGroupId = registry.GetCoatInfo(foalSkinTid).allowedColorGroups;

  // Shapes are inherited independently from the colour group.
  const int32_t maneShape = InheritShape(ancestry, foalGrade, Part::Mane);
  const int32_t tailShape = InheritShape(ancestry, foalGrade, Part::Tail);

  // Resolve the mane from the coat's colour group and the chosen shape.
  result.maneTid = registry.GetRandomManeFromColorAndShape(colorGroupId, maneShape);
  if (result.maneTid == data::InvalidTid)
  {
    spdlog::warn("Genetics: no mane for colour group {} shape {}, using fallback", colorGroupId, maneShape);
    result.maneTid = 1; // White short mane.
  }

  // Match the tail to the mane's exact colour so the pair looks consistent.
  const registry::Color maneColor = registry.GetMane(result.maneTid).color;
  result.tailTid = registry.FindTailByColorAndShape(maneColor, tailShape);
  if (result.tailTid == data::InvalidTid || result.tailTid == 0)
  {
    spdlog::warn("Genetics: no tail matching mane colour for shape {}, using colour-group lookup", tailShape);
    result.tailTid = registry.GetRandomTailByColorGroupAndShape(colorGroupId, tailShape);
    if (result.tailTid == data::InvalidTid)
      result.tailTid = 1; // White short tail.
  }

  return result;
}

data::Tid Genetics::CalculateFoalFace(const data::Tid foalSkinTid)
{
  auto& registry = _serverInstance.GetHorseRegistry();

  const data::Tid faceTid = registry.GetRandomFaceForCoat(foalSkinTid);
  if (faceTid == data::InvalidTid)
  {
    spdlog::warn("Genetics: no face for coat {}, using fallback", foalSkinTid);
    return 1; // First marking.
  }

  return faceTid;
}

uint8_t Genetics::CalculateFoalGrade(const uint8_t mareGrade, const uint8_t stallionGrade)
{
  const uint8_t minGrade = std::min(mareGrade, stallionGrade);
  const uint8_t maxGrade = std::max(mareGrade, stallionGrade);

  const auto& breedingRegistry = _serverInstance.GetBreedingRegistry();

  // Outcome distribution keyed by the grade gap between the parents (breeding.yaml).
  const auto& row = breedingRegistry.GetGradeProbability(maxGrade - minGrade);

  // Columns laid out as [Minus3, Minus2, Minus1, Plus0, Plus1, ...]; column k is offset k-3.
  std::vector<float> probabilities{row.minus3, row.minus2, row.minus1};
  probabilities.insert(probabilities.end(), row.plus.begin(), row.plus.end());

  const float roll = std::uniform_real_distribution<float>(0.0f, 100.0f)(server::util::GetRandomEngine());

  int gradeOffset = -3;
  float cumulative = 0.0f;
  for (size_t i = 0; i < probabilities.size(); ++i)
  {
    cumulative += probabilities[i];
    if (roll < cumulative)
    {
      gradeOffset = static_cast<int>(i) - 3;
      break;
    }
  }

  // Clamp to [1, child grade limit]; the caller may still add a fertility bonus and re-cap.
  const int childGradeLimit = breedingRegistry.GetBreedingParams().childGradeLimit;
  const int finalGrade = static_cast<int>(minGrade) + gradeOffset;
  return static_cast<uint8_t>(std::clamp(finalGrade, 1, childGradeLimit));
}

data::Horse::Stats Genetics::CalculateFoalStats(
  const data::Horse::Stats& mareStats,
  const data::Horse::Stats& stallionStats,
  const uint8_t targetGrade)
{
  const uint32_t minTotal = (targetGrade - 1) * 10;
  const uint32_t maxTotal = targetGrade * 10 - 1;

  const uint32_t targetTotal =
    std::uniform_int_distribution<uint32_t>(minTotal, maxTotal)(server::util::GetRandomEngine());

  // Base each developed stat on the parent average. Low stats are left at zero here and, 
  // so a specialised line stays specialised.
  const auto calcBaseStat = [&](uint32_t mareStat, uint32_t stallionStat) -> uint32_t
  {
    const uint32_t avgStat = (mareStat + stallionStat) / 2;
    if (avgStat <= kLowStatThreshold)
      return 0;

    const int32_t offset = std::uniform_int_distribution<int32_t>(-3, 3)(server::util::GetRandomEngine());
    return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(avgStat) + offset, 0, 100));
  };

  // pass down stray points from low stats, which are the only stats a mutation can land on.
  const auto calcStrayStat = [&](uint32_t mareStat, uint32_t stallionStat) -> uint32_t
  {
    if ((mareStat + stallionStat) / 2 > kLowStatThreshold)
      return 0;

    uint32_t inherited = 0;
    for (uint32_t point = 0; point < mareStat + stallionStat; ++point)
    {
      if (RollPercent() < kStrayPointInheritChance)
        inherited += 1;
    }
    return inherited;
  };

  std::array<uint32_t, 5> stats{
    calcBaseStat(mareStats.agility(), stallionStats.agility()),
    calcBaseStat(mareStats.courage(), stallionStats.courage()),
    calcBaseStat(mareStats.rush(), stallionStats.rush()),
    calcBaseStat(mareStats.endurance(), stallionStats.endurance()),
    calcBaseStat(mareStats.ambition(), stallionStats.ambition())};

  std::array<uint32_t, 5> strayStats{
    calcStrayStat(mareStats.agility(), stallionStats.agility()),
    calcStrayStat(mareStats.courage(), stallionStats.courage()),
    calcStrayStat(mareStats.rush(), stallionStats.rush()),
    calcStrayStat(mareStats.endurance(), stallionStats.endurance()),
    calcStrayStat(mareStats.ambition(), stallionStats.ambition())};

  uint32_t strayTotal = 0;
  for (const uint32_t stat : strayStats)
    strayTotal += stat;

  // drop the stray points if they exceed the target
  if (strayTotal > targetTotal)
  {
    strayStats.fill(0);
    strayTotal = 0;
  }

  // fill the remaining points to reach the target grade's bucket and scale the stats proportionally to fit.
  const uint32_t scaledTarget = targetTotal - strayTotal;

  uint32_t currentTotal = 0;
  for (const uint32_t stat : stats)
    currentTotal += stat;

  if (currentTotal == 0)
  {
    stats.fill(1);
    currentTotal = static_cast<uint32_t>(stats.size());
  }

  if (currentTotal != scaledTarget)
  {
    const double scale = static_cast<double>(scaledTarget) / static_cast<double>(currentTotal);
    uint32_t scaledTotal = 0;
    for (uint32_t& stat : stats)
    {
      stat = static_cast<uint32_t>(stat * scale);
      scaledTotal += stat;
    }

    // Absorb the rounding remainder into the largest stat.
    const int32_t difference = static_cast<int32_t>(scaledTarget) - static_cast<int32_t>(scaledTotal);
    if (difference != 0)
    {
      uint32_t& largest = *std::max_element(stats.begin(), stats.end());
      largest = static_cast<uint32_t>(static_cast<int32_t>(largest) + difference);
    }
  }

  for (size_t i = 0; i < stats.size(); ++i)
    stats[i] = std::min(stats[i] + strayStats[i], 100u);

  ApplyStatMutation(stats);

  data::Horse::Stats result;
  result.agility = stats[0];
  result.courage = stats[1];
  result.rush = stats[2];
  result.endurance = stats[3];
  result.ambition = stats[4];

  return result;
}

void Genetics::ApplyStatMutation(std::array<uint32_t, 5>& stats)
{
  std::vector<size_t> lowStats;
  for (size_t i = 0; i < stats.size(); ++i)
  {
    if (stats[i] <= kLowStatThreshold)
      lowStats.push_back(i);
  }

  if (lowStats.empty())
    return;

  uint32_t& largest = *std::max_element(stats.begin(), stats.end());
  for (uint32_t point = 0; point < kMaxMutationPoints; ++point)
  {
    if (largest <= kLowStatThreshold + 1)
      return;

    const int chance = point == 0 ? kMutationChance : kExtraMutationChance;
    if (RollPercent() >= chance)
      return;

    const size_t pick = std::uniform_int_distribution<size_t>(0, lowStats.size() - 1)(
      server::util::GetRandomEngine());
    stats[lowStats[pick]] += 1;
    largest -= 1;
  }
}

data::Horse::Appearance Genetics::CalculateFoalAppearance(
  const data::Horse::Appearance& mareAppearance,
  const data::Horse::Appearance& stallionAppearance)
{
  const float spread = static_cast<float>(
    _serverInstance.GetBreedingRegistry().GetBreedingParams().appearanceVariation) / 100.0f;

  // Each value is the parent average scaled by a random factor in [1-spread, 1+spread],
  // clamped to the [0, 10] appearance range.
  const auto inherit = [&](uint32_t mareValue, uint32_t stallionValue) -> uint32_t
  {
    const float average = (static_cast<float>(mareValue) + static_cast<float>(stallionValue)) / 2.0f;
    std::uniform_real_distribution<float> variationDist(1.0f - spread, 1.0f + spread);
    const auto value = static_cast<int32_t>(std::lround(average * variationDist(server::util::GetRandomEngine())));
    return static_cast<uint32_t>(std::clamp(value, 0, 10));
  };

  data::Horse::Appearance result;
  result.scale = inherit(mareAppearance.scale(), stallionAppearance.scale());
  result.legLength = inherit(mareAppearance.legLength(), stallionAppearance.legLength());
  result.legVolume = inherit(mareAppearance.legVolume(), stallionAppearance.legVolume());
  result.bodyLength = inherit(mareAppearance.bodyLength(), stallionAppearance.bodyLength());
  result.bodyVolume = inherit(mareAppearance.bodyVolume(), stallionAppearance.bodyVolume());
  return result;
}

Genetics::PotentialResult Genetics::CalculateFoalPotential(
  const data::Uid mareUid,
  const data::Uid stallionUid,
  const data::Tid foalSkinTid,
  const uint32_t foalLineage)
{
  PotentialResult result; // level/value default to 0 for newborns.

  const auto& registry = _serverInstance.GetHorseRegistry();

  const auto readGrowthType = [this](data::Uid uid) -> uint32_t
  {
    uint32_t growthType = 0;
    if (uid == data::InvalidUid)
      return growthType;
    if (const auto record = _serverInstance.GetDataDirector().GetHorse(uid))
    {
      record.Immutable([&growthType](const data::Horse& horse)
      {
        growthType = horse.potential.growthType();
      });
    }
    return growthType;
  };

  const Ancestry ancestry = BuildAncestry(mareUid, stallionUid);
  std::array<uint32_t, 4> grandparentGrowthTypes{};
  for (size_t i = 0; i < grandparentGrowthTypes.size(); ++i)
    grandparentGrowthTypes[i] = readGrowthType(ancestry.grandparents[i]);

  result.growthType = registry.InheritPotentialGrowthType(
    readGrowthType(mareUid),
    readGrowthType(stallionUid),
    grandparentGrowthTypes);

  const auto& acquisition = registry.GetPotentialAcquisition();
  const float lineageSteps = static_cast<float>(std::max<uint32_t>(foalLineage, 1) - 1);
  const auto rollPercent = []()
  {
    return std::uniform_real_distribution<float>(0.0f, 100.0f)(server::util::GetRandomEngine());
  };

  float newChance = acquisition.newBase + acquisition.newPerLineage * lineageSteps;
  switch (registry.GetCoatInfo(foalSkinTid).tier)
  {
    case registry::Coat::Tier::Rare:     newChance += acquisition.newCoatRare; break;
    case registry::Coat::Tier::Uncommon: newChance += acquisition.newCoatUncommon; break;
    case registry::Coat::Tier::Common:   break;
  }

  if (rollPercent() >= newChance)
  {
    spdlog::debug("Genetics: foal gets no potential (chance {}%)", newChance);
    return result;
  }

  // Pick a random potential type from the registry
  const auto& potentialTypes = registry.GetPotentialTypes();
  if (potentialTypes.empty())
  {
    spdlog::warn("Genetics: no potential types configured");
    return result;
  }
  std::uniform_int_distribution<size_t> typeDist(0, potentialTypes.size() - 1);
  result.type = static_cast<uint8_t>(potentialTypes[typeDist(server::util::GetRandomEngine())]);
  result.level = 1;

  return result;
}

float Genetics::StallionCoatBonusMultiplier(
  const uint32_t mareCombo,
  const uint32_t pregnancyChance,
  const uint32_t stallionLineage)
{
  // Bonuses all push the foal towards the stallion's coat. Only the mare's combo counts;
  // the stallion does not contribute a streak of its own.
  const int32_t bonusUnit = _serverInstance.GetBreedingRegistry().GetBreedingParams().inheritanceRateBonusUnit;
  const uint32_t comboBonus = mareCombo * static_cast<uint32_t>(bonusUnit);
  const uint32_t pregnancyBonus = kMaxPregnancyChance - std::min(pregnancyChance, kMaxPregnancyChance);
  const uint32_t lineageBonus = (stallionLineage > 1) ? (stallionLineage - 1) : 0;
  const uint16_t totalBonus = static_cast<uint16_t>(
    std::min<uint32_t>(comboBonus + pregnancyBonus + lineageBonus, 100u));
  return 1.0f + (totalBonus / 100.0f);
}

data::Tid Genetics::CalculateFoalSkin(
  const data::Uid mareUid,
  const data::Uid stallionUid,
  const uint8_t foalGrade,
  const uint32_t mareCombo,
  const uint32_t pregnancyChance)
{
  const auto& registry = _serverInstance.GetHorseRegistry();
  const Ancestry ancestry = BuildAncestry(mareUid, stallionUid);

  const data::Tid mareSkin = ReadPart(mareUid, Part::Skin);
  const data::Tid stallionSkin = ReadPart(stallionUid, Part::Skin);
  if (mareSkin == 0 || stallionSkin == 0)
  {
    spdlog::error("Genetics: parent missing for skin calculation");
    return 1; // Chestnut.
  }

  uint32_t stallionLineage = 1;
  if (const auto record = _serverInstance.GetDataDirector().GetHorse(stallionUid))
    record.Immutable([&](const data::Horse& stallion) { stallionLineage = stallion.lineage(); });

  const float bonusMultiplier =
    StallionCoatBonusMultiplier(mareCombo, pregnancyChance, stallionLineage);

  // Grandparent coats, in roll order (maternal then paternal).
  std::vector<data::Tid> gpSkins;
  for (const data::Uid gpUid : ancestry.grandparents)
  {
    if (const data::Tid skin = ReadPart(gpUid, Part::Skin); skin != 0)
      gpSkins.push_back(skin);
  }

  // Picks a grade-eligible coat at random, weighted by inheritance rate.
  const auto getRandomValidSkin = [&]() -> data::Tid
  {
    std::vector<data::Tid> tids;
    std::vector<float> weights;
    for (const data::Tid tid : registry.GetPossibleCoats())
    {
      const auto& coatInfo = registry.GetCoatInfo(tid);
      if (coatInfo.minGrade <= foalGrade)
      {
        tids.push_back(tid);
        weights.push_back(coatInfo.inheritanceRate);
      }
    }
    return PickWeighted(server::util::GetRandomEngine(), tids, weights, data::Tid{1});
  };

  // Keeps an inherited coat only if the foal's grade can wear it, else rolls random.
  const auto getValidSkinOrRandom = [&](data::Tid skinTid) -> data::Tid
  {
    return registry.GetCoatInfo(skinTid).minGrade <= foalGrade ? skinTid : getRandomValidSkin();
  };

  const float mareWeight = registry.GetCoatInfo(mareSkin).inheritanceRate;
  const float stallionWeight = registry.GetCoatInfo(stallionSkin).inheritanceRate * bonusMultiplier;
  const float gpUnitWeight = 0.5f;
  const auto gpCount = std::min<size_t>(gpSkins.size(), 4);

  std::vector<data::Tid> candidates{mareSkin, stallionSkin};
  std::vector<float> weights{mareWeight, stallionWeight};
  for (size_t i = 0; i < gpCount; ++i)
  {
    candidates.push_back(gpSkins[i]);
    weights.push_back(gpUnitWeight);
  }

  const float parentWeight = mareWeight + stallionWeight + gpUnitWeight * gpCount;
  candidates.push_back(data::InvalidTid);
  weights.push_back(std::max(30.0f, 60.0f - parentWeight * 0.2f));

  const data::Tid chosen = PickWeighted(server::util::GetRandomEngine(), candidates, weights, data::InvalidTid);
  return chosen == data::InvalidTid ? getRandomValidSkin() : getValidSkinOrRandom(chosen);
}

uint32_t Genetics::CalculateLineage(
  const data::Tid foalSkinTid,
  const data::Uid mareUid,
  const data::Uid stallionUid)
{
  // Base 1 for the foal, +2 per parent sharing the coat, +1 per grandparent sharing it.
  uint32_t lineage = 1;
  const Ancestry ancestry = BuildAncestry(mareUid, stallionUid);

  if (ReadPart(ancestry.mare, Part::Skin) == foalSkinTid)
    lineage += 2;
  if (ReadPart(ancestry.stallion, Part::Skin) == foalSkinTid)
    lineage += 2;

  for (const data::Uid gpUid : ancestry.grandparents)
  {
    if (gpUid != data::InvalidUid && ReadPart(gpUid, Part::Skin) == foalSkinTid)
      lineage += 1;
  }

  return std::min(lineage, 9u);
}

} // namespace server
