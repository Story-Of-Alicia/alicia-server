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

#include "libserver/registry/HorseRegistry.hpp"

#include <spdlog/spdlog.h>
#include <yaml-cpp/yaml.h>

#include <libserver/util/Util.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <ranges>

namespace server::registry
{

namespace
{

constexpr uint32_t FigureScaleMin = 2;
constexpr uint32_t FigureScaleMax = 10;

//! Highest potential level; the client shows "MAX" at this level.
constexpr uint32_t MaxPotentialLevel = 11;
//! Highest potential value; ten level-ups of at most +10.
constexpr uint32_t MaxPotentialValue = 100;

//! Rolls a percentage in [0, 100).
float RollPercent()
{
  return std::uniform_real_distribution<float>(0.0f, 100.0f)(server::util::GetRandomEngine());
}

//! Rolls a tier index by the tiers' base weights.
size_t RollGrowthTier(const std::vector<PotentialGrowthTier>& tiers)
{
  std::vector<float> weights;
  weights.reserve(tiers.size());
  for (const auto& tier : tiers)
    weights.emplace_back(tier.baseWeight);

  std::discrete_distribution<size_t> tierDist(weights.begin(), weights.end());
  return tierDist(server::util::GetRandomEngine());
}

//! Picks a growth type uniformly from a tier.
uint32_t PickGrowthTypeFromTier(const PotentialGrowthTier& tier)
{
  std::uniform_int_distribution<size_t> typeDist(0, tier.types.size() - 1);
  return tier.types[typeDist(server::util::GetRandomEngine())];
}

Color ParseColor(const std::string& str)
{
  if (str == "White")      return Color::White;
  if (str == "Brown")      return Color::Brown;
  if (str == "DarkBrown")  return Color::DarkBrown;
  if (str == "Grey")       return Color::Grey;
  if (str == "Black")      return Color::Black;
  throw std::runtime_error("Unknown color: " + str);
}

// Maps ManeTailColor IDs (from MountColorGroupInfo) to Color enum.
// 1=Black, 2=White, 3=Brown, 4=DarkBrown, 5=Grey
Color ParseManeTailColorId(int id)
{
  switch (id)
  {
    case 1: return Color::Black;
    case 2: return Color::White;
    case 3: return Color::Brown;
    case 4: return Color::DarkBrown;
    case 5: return Color::Grey;
    default: throw std::runtime_error("Unknown ManeTailColor ID: " + std::to_string(id));
  }
}

} // anon namespace

HorseRegistry::HorseRegistry()
{
}

void HorseRegistry::Clear()
{
  _colorGroups.clear();
  _coats.clear();
  _faces.clear();
  _manes.clear();
  _tails.clear();
  _possibleCoats.clear();
  _possibleFaces.clear();
  _facesByType.clear();
  _possibleManes.clear();
  _possibleTails.clear();
  _potentialGrowth.clear();
  _potentialGrowthTiers.clear();
  _potentialGrowthTierOf.clear();
  _potentialGrowthInheritance = {};
  _potentialAcquisition = {};
  _potentialLevels.clear();
  _potentials.clear();
  _potentialTypes.clear();
  _masteryParams = {};
  _masteryRewards.clear();
  _tendencies.clear();
  _groupForces.clear();
  _levelUpPoints = {};
  _grades.clear();
  _emblems.clear();
  _emblemRatios.clear();
  maneTailColorGroups.clear();
  _manesByColorAndShape.clear();
  _tailsByColorAndShape.clear();
}

void HorseRegistry::ReadConfig(const std::filesystem::path& configPath)
{
  // Horse tables are split across category files under the config directory.
  // Merge their top-level sections into a single node so the parsing below
  // stays uniform regardless of which file a section lives in.
  YAML::Node root;
  for (const auto* file : {"appearance.yaml", "potential.yaml", "progression.yaml", "emblems.yaml"})
  {
    const auto node = YAML::LoadFile((configPath / file).string());
    for (const auto& entry : node)
      root[entry.first.as<std::string>()] = entry.second;
  }

  Clear();

  for (const auto& node : root["colorGroups"])
  {
    std::vector<Color> colors;
    for (const auto& idNode : node["colorIds"])
    {
      const Color c = ParseManeTailColorId(idNode.as<int32_t>());
      if (std::find(colors.begin(), colors.end(), c) == colors.end())
        colors.push_back(c);
    }
    _colorGroups.push_back(std::move(colors));
  }

  for (const auto& node : root["coats"])
  {
    const auto tid = node["tid"].as<data::Tid>();
    _coats[tid] = Coat{
      .tid = tid,
      .faceType = node["faceType"].as<int32_t>(),
      .minGrade = node["minGrade"].as<int32_t>(),
      .tier = static_cast<Coat::Tier>(node["tier"].as<int32_t>()),
      .inheritanceRate = node["inheritanceRate"].as<float>(),
      .allowedColorGroups = node["allowedColorGroups"].as<int32_t>(),
    };
    _possibleCoats.emplace_back(tid);
  }

  for (const auto& node : root["faces"])
  {
    const auto tid = node["tid"].as<data::Tid>();
    const auto type = node["type"].as<int32_t>();
    _faces[tid] = Face{
      .tid = tid,
      .type = type,
    };
    _possibleFaces.emplace_back(tid);
    _facesByType[type].emplace_back(tid);
  }

  for (const auto& node : root["manes"])
  {
    const auto tid = node["tid"].as<data::Tid>();
    _manes[tid] = Mane{
      .tid = tid,
      .color = ParseColor(node["color"].as<std::string>()),
      .shape = node["shape"].as<int32_t>(),
      .inheritanceRate = node["inheritanceRate"].as<float>(),
      .minGrade = node["minGrade"].as<int32_t>(),
      .tier = node["tier"].as<int32_t>(),
    };
    _possibleManes.emplace_back(tid);
  }

  for (const auto& node : root["tails"])
  {
    const auto tid = node["tid"].as<data::Tid>();
    _tails[tid] = Tail{
      .tid = tid,
      .color = ParseColor(node["color"].as<std::string>()),
      .shape = node["shape"].as<int32_t>(),
      .inheritanceRate = node["inheritanceRate"].as<float>(),
      .minGrade = node["minGrade"].as<int32_t>(),
      .tier = node["tier"].as<int32_t>(),
    };
    _possibleTails.emplace_back(tid);
  }

  for (const auto& node : root["potentialGrowth"])
  {
    const auto type = node["type"].as<uint32_t>();
    PotentialGrowth pg{ .type = type };

    const auto weightsNode = node["weights"];
    for (size_t i = 0; i < pg.weights.size(); ++i)
      pg.weights[i] = weightsNode[i].as<float>();

    _potentialGrowth[type] = pg;
  }

  // Growth tiers, ordered from worst to best.
  for (const auto& node : root["potentialGrowthTiers"])
  {
    PotentialGrowthTier tier{
      .name = node["name"].as<std::string>(),
      .baseWeight = node["baseWeight"].as<float>(),
      .types = {},
    };

    for (const auto& typeNode : node["types"])
    {
      const auto type = typeNode.as<uint32_t>();
      if (not _potentialGrowth.contains(type))
      {
        spdlog::warn("Potential growth tier '{}' lists unknown growth type {}", tier.name, type);
        continue;
      }
      if (_potentialGrowthTierOf.contains(type))
      {
        spdlog::warn("Potential growth type {} is listed in more than one tier", type);
        continue;
      }

      _potentialGrowthTierOf[type] = _potentialGrowthTiers.size();
      tier.types.emplace_back(type);
    }

    if (tier.types.empty())
    {
      spdlog::warn("Potential growth tier '{}' has no valid growth types, skipping", tier.name);
      continue;
    }

    _potentialGrowthTiers.emplace_back(std::move(tier));
  }

  for (const auto& type : _potentialGrowth | std::views::keys)
  {
    if (not _potentialGrowthTiers.empty() && not _potentialGrowthTierOf.contains(type))
      spdlog::warn("Potential growth type {} is not in any tier and will never be rolled", type);
  }

  if (const auto& node = root["potentialGrowthInheritance"])
  {
    auto& inheritance = _potentialGrowthInheritance;
    inheritance.lineageChance = node["lineageChance"].as<float>(inheritance.lineageChance);
    inheritance.parentWeight = node["parentWeight"].as<float>(inheritance.parentWeight);
    inheritance.grandparentWeight = node["grandparentWeight"].as<float>(inheritance.grandparentWeight);
    inheritance.driftDown = node["driftDown"].as<float>(inheritance.driftDown);
    inheritance.driftSame = node["driftSame"].as<float>(inheritance.driftSame);
    inheritance.driftUp = node["driftUp"].as<float>(inheritance.driftUp);
    inheritance.copyChance = node["copyChance"].as<float>(inheritance.copyChance);

    const auto unknownTierName = node["unknownTier"].as<std::string>("");
    const auto unknownTierIter = std::ranges::find(
      _potentialGrowthTiers, unknownTierName, &PotentialGrowthTier::name);
    if (unknownTierIter != _potentialGrowthTiers.end())
    {
      inheritance.unknownTier = static_cast<size_t>(
        std::distance(_potentialGrowthTiers.begin(), unknownTierIter));
    }
    else
    {
      // Fall back to the middle tier.
      inheritance.unknownTier = _potentialGrowthTiers.empty() ? 0 : _potentialGrowthTiers.size() / 2;
      if (not unknownTierName.empty())
        spdlog::warn("Unknown potential growth tier '{}' for unknownTier", unknownTierName);
    }
  }
  else if (not _potentialGrowthTiers.empty())
  {
    _potentialGrowthInheritance.unknownTier = _potentialGrowthTiers.size() / 2;
  }

  if (const auto& node = root["potentialAcquisition"])
  {
    auto& acquisition = _potentialAcquisition;
    acquisition.newBase = node["newBase"].as<float>(acquisition.newBase);
    acquisition.newPerLineage = node["newPerLineage"].as<float>(acquisition.newPerLineage);
    acquisition.newCoatUncommon = node["newCoatUncommon"].as<float>(acquisition.newCoatUncommon);
    acquisition.newCoatRare = node["newCoatRare"].as<float>(acquisition.newCoatRare);
  }

  for (const auto& node : root["potentialLevels"])
  {
    _potentialLevels.emplace_back(PotentialLevel{
      .level = node["level"].as<uint32_t>(),
      .requiredClassProgression = node["exp"].as<uint32_t>(),
    });
  }

  for (const auto& node : root["potentials"])
  {
    const auto type = node["type"].as<uint32_t>();
    _potentials[type] = PotentialInfo{
      .type = type,
      .name = node["name"].as<std::string>(),
      .chanceBp = node["chanceBp"].as<uint32_t>(0),
      .durationBonusMs = node["durationBonusMs"].as<uint32_t>(0),
    };
    _potentialTypes.push_back(type);
  }

  {
    const auto& params = root["mastery"]["params"];
    _masteryParams = MasteryParams{
      .spurMagicCount = params["spurMagicCount"].as<uint32_t>(),
      .jumpCount = params["jumpCount"].as<uint32_t>(),
      .slidingTime = params["slidingTime"].as<uint32_t>(),
      .glidingDistance = params["glidingDistance"].as<uint32_t>(),
    };
  }

  for (const auto& node : root["mastery"]["rewards"])
  {
    _masteryRewards.push_back(MasteryReward{
      .percent = node["percent"].as<uint32_t>(),
      .userExpAdd = node["userExpAdd"].as<uint32_t>(),
      .gameMoneyAdd = node["gameMoneyAdd"].as<uint32_t>(),
    });
  }

  for (const auto& node : root["tendencies"])
  {
    const auto tendency = node["tendency"].as<uint32_t>();
    _tendencies[tendency] = TendencyRatio{
      .tendency = tendency,
      .buyRatio = node["buyRatio"].as<int32_t>(),
      .breedingRatio = node["breedingRatio"].as<int32_t>(),
    };
  }

  for (const auto& node : root["groupForces"])
  {
    const auto id = node["id"].as<uint32_t>();
    GroupForce gf{
      .id = id,
      .affectToAll = node["affectToAll"].as<bool>(),
      .action = node["action"].as<int32_t>(),
    };
    for (const auto& cNode : node["conditions"])
      gf.conditions.push_back({
        .tendency = cNode["tendency"].as<int32_t>(),
        .count = cNode["count"].as<int32_t>(),
      });
    for (const auto& eNode : node["effects"])
      gf.effects.push_back({
        .effect = eNode["effect"].as<int32_t>(),
        .param = eNode["param"].as<std::string>(),
      });
    _groupForces[id] = std::move(gf);
  }

  {
    const auto& lup = root["levelUpPoints"];
    _levelUpPoints = LevelUpPoints{
      .base = lup["base"].as<int32_t>(),
      .exp10 = lup["exp10"].as<int32_t>(),
      .exp20 = lup["exp20"].as<int32_t>(),
    };
  }

  for (const auto& node : root["grades"])
  {
    const auto grade = node["grade"].as<uint32_t>();
    _grades[grade] = GradeInfo{
      .grade = grade,
      .minStatSum = node["minStatSum"].as<int32_t>(),
      .pregnantValue = node["pregnantValue"].as<int32_t>(),
    };
  }

  for (const auto& node : root["emblems"])
  {
    const auto id = node["id"].as<uint32_t>();
    _emblems[id] = EmblemInfo{
      .id = id,
      .odds = node["odds"].as<uint32_t>(),
    };
  }

  for (const auto& node : root["emblemRatios"])
  {
    const auto odds = node["odds"].as<uint32_t>();
    _emblemRatios[odds] = EmblemRatio{
      .odds = odds,
      .ratio = node["ratio"].as<int32_t>(),
    };
  }

  for (const auto& [tid, mane] : _manes)
  {
    for (int32_t groupId = 0; groupId < static_cast<int32_t>(_colorGroups.size()); ++groupId)
    {
      const auto& colors = _colorGroups[groupId];
      if (std::find(colors.begin(), colors.end(), mane.color) != colors.end())
        _manesByColorAndShape[groupId][mane.shape].push_back(tid);
    }
  }

  for (const auto& [tid, tail] : _tails)
  {
    for (int32_t groupId = 0; groupId < static_cast<int32_t>(_colorGroups.size()); ++groupId)
    {
      const auto& colors = _colorGroups[groupId];
      if (std::find(colors.begin(), colors.end(), tail.color) != colors.end())
        _tailsByColorAndShape[groupId][tail.shape].push_back(tid);
    }
  }
}

void HorseRegistry::BuildDefaultHorse(
  data::Horse& horse,
  data::Tid horseTid)
{
  constexpr uint32_t DefaultHorseStamina = 4000;
  constexpr uint32_t DefaultHorseBoredom = 25;
  constexpr uint32_t DefaultHorseAppearanceValue = 5;

  const auto now = data::Clock::now();

  horse.tid() = horseTid;
  horse.dateOfBirth() = now;
  horse.mountCondition.stamina = DefaultHorseStamina;
  horse.mountCondition.boredom = DefaultHorseBoredom;
  horse.mountCondition.lastDailyCareTick = now;
  horse.tendency() = 1;
  horse.clazz = 1;
  horse.grade = 1;

  horse.appearance.scale() = DefaultHorseAppearanceValue;
  horse.appearance.legLength() = DefaultHorseAppearanceValue;
  horse.appearance.legVolume() = DefaultHorseAppearanceValue;
  horse.appearance.bodyLength() = DefaultHorseAppearanceValue;
  horse.appearance.bodyVolume() = DefaultHorseAppearanceValue;

  // Default brown horse, as seen for TID 20001
  horse.parts.skinTid() = 1;
  horse.parts.faceTid() = 1;
  horse.parts.maneTid() = 3;
  horse.parts.tailTid() = 3;
}

void HorseRegistry::BuildRandomHorse(
  data::Horse::Parts& parts,
  data::Horse::Appearance& appearance)
{
  // Pick a random coat.
  std::uniform_int_distribution<size_t> coatRandomDist(
    0, _possibleCoats.size() - 1);

  const Coat& coat = _coats.at(_possibleCoats[coatRandomDist(server::util::GetRandomEngine())]);
  parts.skinTid = coat.tid;

  // Pick a random face the coat may wear.
  if (const data::Tid faceTid = GetRandomFaceForCoat(coat.tid); faceTid != data::InvalidTid)
    parts.faceTid = faceTid;

  {
    // Pick a random mane.
    std::uniform_int_distribution<size_t> maneRandomDist(
      0, _possibleManes.size() - 1);

    const Mane& mane = _manes.at(_possibleManes[maneRandomDist(server::util::GetRandomEngine())]);
    parts.maneTid = mane.tid;
  }

  {
    // Pick a random tail.
    std::uniform_int_distribution<size_t> tailRandomDist(
      0, _possibleTails.size() - 1);

    const Tail& tail = _tails.at(_possibleTails[tailRandomDist(server::util::GetRandomEngine())]);
    parts.tailTid = tail.tid;
  }

  std::uniform_int_distribution figureScaleDist(FigureScaleMin, FigureScaleMax);
  const uint32_t scale = figureScaleDist(server::util::GetRandomEngine());
  appearance.scale =  scale;
  appearance.legLength = scale;
  appearance.legVolume = scale;
  appearance.bodyLength = scale;
  appearance.bodyVolume = scale;
}

void HorseRegistry::GiveHorseRandomPotential(
  data::Horse::Potential& potential)
{
  std::uniform_int_distribution<size_t> typeDist(0, _potentialTypes.size() - 1);
  potential.type = _potentialTypes[typeDist(server::util::GetRandomEngine())];
  // A new potential starts at level 1 with no value; it grows with class progress.
  potential.level = 1u;
  potential.value = 0u;
  if (GetPotentialGrowth(potential.growthType()) == nullptr)
    potential.growthType = RollPotentialGrowthType();
}

const Coat& HorseRegistry::GetCoatInfo(data::Tid coatTid) const
{
  auto it = _coats.find(coatTid);
  if (it != _coats.end())
  {
    return it->second;
  }
  
  // Fallback to Chestnut (coat 1) if not found
  static const Coat invalidCoat{.tid = 1, .faceType = 0, .minGrade = 1, .tier = Coat::Tier::Common, .allowedColorGroups = 0};
  return invalidCoat;
}

data::Tid HorseRegistry::GetRandomManeFromColorAndShape(int32_t colorGroupId, int32_t shape)
{
  auto groupIt = _manesByColorAndShape.find(colorGroupId);
  if (groupIt == _manesByColorAndShape.end())
  {
    return data::InvalidTid;
  }

  auto shapeIt = groupIt->second.find(shape);
  if (shapeIt == groupIt->second.end() || shapeIt->second.empty())
  {
    return data::InvalidTid;
  }

  const auto& candidates = shapeIt->second;
  std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
  return candidates[dist(server::util::GetRandomEngine())];
}

data::Tid HorseRegistry::GetRandomTailByColorGroupAndShape(int32_t colorGroupId, int32_t shape)
{
  auto groupIt = _tailsByColorAndShape.find(colorGroupId);
  if (groupIt == _tailsByColorAndShape.end())
  {
    return data::InvalidTid;
  }

  auto shapeIt = groupIt->second.find(shape);
  if (shapeIt == groupIt->second.end() || shapeIt->second.empty())
  {
    return data::InvalidTid;
  }

  const auto& candidates = shapeIt->second;
  std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
  return candidates[dist(server::util::GetRandomEngine())];
}

int32_t HorseRegistry::GetManeColorGroupId(data::Tid maneTid) const
{
  auto it = _manes.find(maneTid);
  if (it == _manes.end())
    return -1;

  const Color maneColor = it->second.color;
  for (int32_t groupId = 0; groupId < static_cast<int32_t>(_colorGroups.size()); ++groupId)
  {
    const auto& colors = _colorGroups[groupId];
    if (std::find(colors.begin(), colors.end(), maneColor) != colors.end())
      return groupId;
  }

  return -1;
}

int32_t HorseRegistry::GetTailColorGroupId(data::Tid tailTid) const
{
  auto it = _tails.find(tailTid);
  if (it == _tails.end())
    return -1;

  const Color tailColor = it->second.color;
  for (int32_t groupId = 0; groupId < static_cast<int32_t>(_colorGroups.size()); ++groupId)
  {
    const auto& colors = _colorGroups[groupId];
    if (std::find(colors.begin(), colors.end(), tailColor) != colors.end())
      return groupId;
  }

  return -1;
}

data::Tid HorseRegistry::FindTailByColorAndShape(Color color, int32_t shape) const
{
  for (const auto& [tailTid, tailInfo] : _tails)
  {
    if (tailInfo.color == color && tailInfo.shape == shape)
    {
      return tailTid;
    }
  }
  return data::InvalidTid;
}

const Mane& HorseRegistry::GetMane(data::Tid tid) const
{
  auto it = _manes.find(tid);
  if (it != _manes.end())
  {
    return it->second;
  }
  
  // Fallback to white short mane (TID 1) if not found
  static const Mane invalidMane{.tid = 1, .color = Color::White, .shape = 1, .inheritanceRate = 30.0f, .minGrade = 1, .tier = 1};
  return invalidMane;
}

const Tail& HorseRegistry::GetTail(data::Tid tid) const
{
  auto it = _tails.find(tid);
  if (it != _tails.end())
  {
    return it->second;
  }
  
  // Fallback to white medium tail (TID 1) if not found
  static const Tail invalidTail{.tid = 1, .color = Color::White, .shape = 1, .inheritanceRate = 30.0f, .minGrade = 1, .tier = 1};
  return invalidTail;
}

const std::vector<data::Tid>& HorseRegistry::GetPossibleCoats() const
{
  return _possibleCoats;
}

data::Tid HorseRegistry::GetRandomFaceForCoat(data::Tid coatTid)
{
  // The coat's faceType selects which faces it may wear; faceType 0 resolves to the
  // blank face, so a coat that carries no marking still gets a valid face.
  const int32_t faceType = GetCoatInfo(coatTid).faceType;

  auto it = _facesByType.find(faceType);
  if (it == _facesByType.end() || it->second.empty())
  {
    spdlog::warn("No faces configured for face type {} (coat {})", faceType, coatTid);
    return data::InvalidTid;
  }

  const auto& faces = it->second;
  std::uniform_int_distribution<size_t> faceRandomDist(0, faces.size() - 1);
  return faces[faceRandomDist(server::util::GetRandomEngine())];
}

namespace
{

template <typename PartMap>
std::vector<ShapeInheritance> AggregateShapeInheritance(const PartMap& parts)
{
  struct Aggregate
  {
    data::Tid representativeTid{data::InvalidTid};
    int32_t minGrade{0};
    float inheritanceRate{0.0f};
  };

  std::map<int32_t, Aggregate> byShape;
  for (const auto& [tid, part] : parts)
  {
    auto [it, inserted] = byShape.try_emplace(
      part.shape, Aggregate{tid, part.minGrade, part.inheritanceRate});
    if (inserted)
      continue;

    it->second.minGrade = std::min(it->second.minGrade, part.minGrade);
    if (tid < it->second.representativeTid)
    {
      it->second.representativeTid = tid;
      it->second.inheritanceRate = part.inheritanceRate;
    }
  }

  std::vector<ShapeInheritance> result;
  result.reserve(byShape.size());
  for (const auto& [shape, aggregate] : byShape)
    result.push_back({shape, aggregate.minGrade, aggregate.inheritanceRate});
  return result;
}

} // namespace

std::vector<ShapeInheritance> HorseRegistry::GetManeShapeInheritance() const
{
  return AggregateShapeInheritance(_manes);
}

std::vector<ShapeInheritance> HorseRegistry::GetTailShapeInheritance() const
{
  return AggregateShapeInheritance(_tails);
}

const PotentialInfo* HorseRegistry::GetPotentialInfo(uint32_t type) const
{
  auto it = _potentials.find(type);
  return it != _potentials.end() ? &it->second : nullptr;
}

const std::vector<uint32_t>& HorseRegistry::GetPotentialTypes() const
{
  return _potentialTypes;
}

const PotentialGrowth* HorseRegistry::GetPotentialGrowth(uint32_t type) const
{
  auto it = _potentialGrowth.find(type);
  return it != _potentialGrowth.end() ? &it->second : nullptr;
}

const std::vector<PotentialLevel>& HorseRegistry::GetPotentialLevels() const
{
  return _potentialLevels;
}

const MasteryParams& HorseRegistry::GetMasteryParams() const
{
  return _masteryParams;
}

const std::vector<MasteryReward>& HorseRegistry::GetMasteryRewards() const
{
  return _masteryRewards;
}

const TendencyRatio* HorseRegistry::GetTendencyRatio(uint32_t tendency) const
{
  auto it = _tendencies.find(tendency);
  return it != _tendencies.end() ? &it->second : nullptr;
}

const GroupForce* HorseRegistry::GetGroupForce(uint32_t id) const
{
  auto it = _groupForces.find(id);
  return it != _groupForces.end() ? &it->second : nullptr;
}

const LevelUpPoints& HorseRegistry::GetLevelUpPoints() const
{
  return _levelUpPoints;
}

uint32_t HorseRegistry::GetCumulativeClassExp(uint32_t level) const
{
  if (level <= 1)
    return 0;

  const auto base = static_cast<uint32_t>(_levelUpPoints.base);
  const auto exp10 = static_cast<uint32_t>(_levelUpPoints.exp10);
  const auto exp20 = static_cast<uint32_t>(_levelUpPoints.exp20);

  // Number of level-ups needed to reach `level` from level 1.
  const uint32_t transitions = level - 1;

  // Levels 1-10 cost `base`, 11-20 cost `exp10`, 21-30 cost `exp20`.
  uint32_t total = std::min<uint32_t>(transitions, 10) * base;
  if (transitions > 10)
    total += std::min<uint32_t>(transitions - 10, 10) * exp10;
  if (transitions > 20)
    total += (transitions - 20) * exp20;

  return total;
}

void HorseRegistry::ApplyClassProgress(data::Horse& horse, uint32_t gainedExp) const
{
  constexpr uint32_t MaxClass = 30;

  uint32_t level = std::max<uint32_t>(horse.clazz(), 1);
  if (level >= MaxClass)
    return;

  // clazzProgress is the lifetime total; advance the cached class while the
  // next level's cumulative requirement is met.
  horse.clazzProgress() += gainedExp;

  while (level < MaxClass
    && horse.clazzProgress() >= GetCumulativeClassExp(level + 1))
  {
    level += 1;
    horse.growthPoints() += level == MaxClass ? 2 : 1;
  }

  horse.clazz() = level;
}

uint32_t HorseRegistry::ApplyPotentialGrowth(data::Horse& horse) const
{
  if (horse.potential.type() == 0)
    return 0;

  uint32_t targetLevel = 1;
  for (const auto& potentialLevel : _potentialLevels)
  {
    if (horse.clazzProgress() >= potentialLevel.requiredClassProgression)
      targetLevel = std::max(targetLevel, potentialLevel.level);
  }
  targetLevel = std::min(targetLevel, MaxPotentialLevel);

  uint32_t level = std::max<uint32_t>(horse.potential.level(), 1);
  if (level >= targetLevel)
    return 0;

  // Potentials from before growth types existed get one on their next level-up.
  if (GetPotentialGrowth(horse.potential.growthType()) == nullptr)
    horse.potential.growthType() = RollPotentialGrowthType();

  const auto* growth = GetPotentialGrowth(horse.potential.growthType());
  if (growth == nullptr)
    return 0;

  // Each level-up gains +1 ... +10 points, with the odds of the horse's growth type.
  std::discrete_distribution<uint32_t> pointsDist(growth->weights.begin(), growth->weights.end());

  uint32_t gainedPoints = 0;
  while (level < targetLevel)
  {
    gainedPoints += pointsDist(server::util::GetRandomEngine()) + 1;
    level += 1;
  }

  horse.potential.value() = std::min(horse.potential.value() + gainedPoints, MaxPotentialValue);
  horse.potential.level() = level;
  return gainedPoints;
}

const PotentialAcquisition& HorseRegistry::GetPotentialAcquisition() const
{
  return _potentialAcquisition;
}

uint32_t HorseRegistry::RollPotentialGrowthType() const
{
  if (not _potentialGrowthTiers.empty())
    return PickGrowthTypeFromTier(_potentialGrowthTiers[RollGrowthTier(_potentialGrowthTiers)]);

  // No tiers configured, pick uniformly from all growth types.
  if (_potentialGrowth.empty())
    return 0;

  std::vector<uint32_t> types;
  types.reserve(_potentialGrowth.size());
  for (const auto& type : _potentialGrowth | std::views::keys)
    types.emplace_back(type);

  std::uniform_int_distribution<size_t> typeDist(0, types.size() - 1);
  return types[typeDist(server::util::GetRandomEngine())];
}

uint32_t HorseRegistry::InheritPotentialGrowthType(
  const uint32_t mareGrowthType,
  const uint32_t stallionGrowthType,
  const std::array<uint32_t, 4>& grandparentGrowthTypes) const
{
  if (_potentialGrowthTiers.empty())
    return RollPotentialGrowthType();

  const auto& params = _potentialGrowthInheritance;
  const auto lastTier = static_cast<int64_t>(_potentialGrowthTiers.size() - 1);

  const auto tierOf = [this, &params](uint32_t growthType) -> size_t
  {
    const auto it = _potentialGrowthTierOf.find(growthType);
    return it != _potentialGrowthTierOf.cend() ? it->second : params.unknownTier;
  };

  size_t tierIndex = 0;
  if (RollPercent() >= params.lineageChance)
  {
    tierIndex = RollGrowthTier(_potentialGrowthTiers);
  }
  else
  {
    // Weighted lineage score over the tiers of both parents and all four grandparents.
    float score = params.parentWeight * static_cast<float>(
      tierOf(mareGrowthType) + tierOf(stallionGrowthType));
    for (const auto grandparentGrowthType : grandparentGrowthTypes)
      score += params.grandparentWeight * static_cast<float>(tierOf(grandparentGrowthType));

    const float totalWeight = 2.0f * params.parentWeight + 4.0f * params.grandparentWeight;
    score = totalWeight > 0.0f
      ? score / totalWeight
      : static_cast<float>(params.unknownTier);

    // The fractional part of the score is the chance to round up.
    const float wholeTier = std::floor(score);
    auto lineageTier = static_cast<int64_t>(wholeTier);
    if (RollPercent() < (score - wholeTier) * 100.0f)
      lineageTier += 1;

    // Drift one tier down or up from the lineage.
    const std::array<float, 3> driftWeights{params.driftDown, params.driftSame, params.driftUp};
    std::discrete_distribution<int32_t> driftDist(driftWeights.begin(), driftWeights.end());
    lineageTier += driftDist(server::util::GetRandomEngine()) - 1;

    tierIndex = static_cast<size_t>(std::clamp<int64_t>(lineageTier, 0, lastTier));
  }

  // A parent in the foal's tier may pass on its exact growth type.
  std::vector<uint32_t> parentTypesInTier;
  for (const auto parentGrowthType : {mareGrowthType, stallionGrowthType})
  {
    const auto it = _potentialGrowthTierOf.find(parentGrowthType);
    if (it != _potentialGrowthTierOf.cend() && it->second == tierIndex)
      parentTypesInTier.emplace_back(parentGrowthType);
  }

  if (not parentTypesInTier.empty() && RollPercent() < params.copyChance)
  {
    std::uniform_int_distribution<size_t> parentDist(0, parentTypesInTier.size() - 1);
    return parentTypesInTier[parentDist(server::util::GetRandomEngine())];
  }

  return PickGrowthTypeFromTier(_potentialGrowthTiers[tierIndex]);
}

const GradeInfo* HorseRegistry::GetGradeInfo(uint32_t grade) const
{
  auto it = _grades.find(grade);
  return it != _grades.end() ? &it->second : nullptr;
}

uint32_t HorseRegistry::GetGradeForStatSum(int32_t statSum) const
{
  // The highest grade whose minStatSum the stat sum reaches; never below 1.
  uint32_t result = 1;
  for (const auto& [grade, info] : _grades)
  {
    if (statSum >= info.minStatSum && grade > result)
      result = grade;
  }
  return result;
}

const EmblemInfo* HorseRegistry::GetEmblemInfo(uint32_t id) const
{
  auto it = _emblems.find(id);
  return it != _emblems.end() ? &it->second : nullptr;
}

const EmblemRatio* HorseRegistry::GetEmblemRatio(uint32_t odds) const
{
  auto it = _emblemRatios.find(odds);
  return it != _emblemRatios.end() ? &it->second : nullptr;
}

std::vector<EmblemRatio> HorseRegistry::GetEmblemRatios() const
{
  std::vector<EmblemRatio> result;
  result.reserve(_emblemRatios.size());
  for (const auto& [odds, ratio] : _emblemRatios)
    result.push_back(ratio);
  return result;
}

std::vector<uint32_t> HorseRegistry::GetEmblemsByOdds(uint32_t odds) const
{
  std::vector<uint32_t> result;
  for (const auto& [id, emblem] : _emblems)
  {
    if (emblem.odds == odds)
      result.push_back(id);
  }
  return result;
}

} // namespace server