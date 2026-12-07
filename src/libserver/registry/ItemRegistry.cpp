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

#include <libserver/registry/ItemRegistry.hpp>

#include <spdlog/spdlog.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cassert>
#include <ranges>

namespace server::registry
{

namespace
{
void ReadCharacterPartInfo(
  Item::CharacterPartInfo& characterPartInfo,
  const YAML::Node& yaml)
{
  characterPartInfo.characterId = yaml["characterId"].as<
    decltype(Item::CharacterPartInfo::characterId)>(),
  characterPartInfo.slot = static_cast<Item::CharacterPartInfo::Slot>(
    yaml["slot"].as<uint32_t>());
}

void ReadMountPartInfo(
  Item::MountPartInfo& mountPartInfo,
  const YAML::Node& yaml)
{
  mountPartInfo.slot = static_cast<Item::MountPartInfo::Slot>(
    yaml["slot"].as<uint32_t>());
}

void ReadMountPartSetInfo(
  Item::MountPartSetInfo& mountPartSetInfo,
  const YAML::Node& yaml)
{
  mountPartSetInfo.skinId = yaml["skinId"].as<
    decltype(Item::MountPartSetInfo::skinId)>();
  mountPartSetInfo.maneId = yaml["maneId"].as<
    decltype(Item::MountPartSetInfo::maneId)>();
  mountPartSetInfo.tailId = yaml["tailId"].as<
    decltype(Item::MountPartSetInfo::tailId)>();
  mountPartSetInfo.faceId = yaml["faceId"].as<
    decltype(Item::MountPartSetInfo::faceId)>();
  mountPartSetInfo.scale = yaml["scale"].as<
    decltype(Item::MountPartSetInfo::scale)>();
  mountPartSetInfo.legLength = yaml["legLength"].as<
    decltype(Item::MountPartSetInfo::legLength)>();
  mountPartSetInfo.legVolume = yaml["legVolume"].as<
    decltype(Item::MountPartSetInfo::legVolume)>();
  mountPartSetInfo.bodyLength = yaml["bodyLength"].as<
    decltype(Item::MountPartSetInfo::bodyLength)>();
  mountPartSetInfo.bodyVolume = yaml["bodyVolume"].as<
    decltype(Item::MountPartSetInfo::bodyVolume)>();
  mountPartSetInfo.emblemId = yaml["emblemId"].as<
    decltype(Item::MountPartSetInfo::emblemId)>();
}

void ReadCareParameters(
  Item::CareParameters& careParameters,
  const YAML::Node& yaml)
{
  careParameters.cleanPoints = yaml["cleanPoints"].as<
    decltype(careParameters.cleanPoints)>();
  careParameters.polishPoints = yaml["polishPoints"].as<
    decltype(careParameters.cleanPoints)>();
  careParameters.parts = static_cast<Item::CareParameters::Part>(
    yaml["parts"].as<uint32_t>());
}

void ReadCureParameters(
  Item::CureParameters& cureParameters,
  const YAML::Node& yaml)
{
  cureParameters.injury = yaml["injury"].as<decltype(
    Item::CureParameters::injury)>();
}

void ReadFoodParameters(
  Item::FoodParameters& foodParameters,
  const YAML::Node& yaml)
{
  foodParameters.feedType = static_cast<Item::FoodParameters::FeedType>(
    yaml["feedType"].as<uint32_t>());
  foodParameters.friendlinessPoints = yaml["friendlinessPoints"].as<decltype(
    Item::FoodParameters::friendlinessPoints)>();
  foodParameters.plenitudePoints = yaml["plenitudePoints"].as<decltype(
    Item::FoodParameters::plenitudePoints)>();
  foodParameters.preferenceType = yaml["preferenceType"].as<decltype(
    Item::FoodParameters::preferenceType)>();
}

void ReadPlayParameters(
  Item::PlayParameters& playParameters,
  const YAML::Node& yaml)
{
  playParameters.friendlinessPoints = yaml["friendlinessPoints"].as<decltype(
    Item::PlayParameters::friendlinessPoints)>();
  playParameters.friendlinessPointsOnFailure = yaml["friendlinessPointsOnFailure"].as<decltype(
    Item::PlayParameters::friendlinessPointsOnFailure)>();
  playParameters.charmPoints = yaml["charmPoints"].as<decltype(
    Item::PlayParameters::charmPoints)>();
  playParameters.charmPointsOnFailure = yaml["charmPointsOnFailure"].as<decltype(
    Item::PlayParameters::charmPointsOnFailure)>();
  playParameters.minAttachment = yaml["minAttachment"].as<decltype(
    Item::PlayParameters::minAttachment)>();
  playParameters.maxAttachment = yaml["maxAttachment"].as<decltype(
    Item::PlayParameters::maxAttachment)>();
}

void ReadShopInfo(
  Item::ShopInfo& shopInfo,
  const YAML::Node& yaml)
{
  shopInfo.isPurchasable = yaml["isPurchasable"].as<bool>(true);
  shopInfo.moneyType = static_cast<Item::ShopInfo::MoneyType>(
    yaml["moneyType"].as<uint32_t>(0));
  shopInfo.goodsType = static_cast<Item::ShopInfo::GoodsType>(
    yaml["goodsType"].as<uint32_t>(0));

  if (const auto priceRangesNode = yaml["priceRanges"])
  {
    for (const auto& node : priceRangesNode)
    {
      shopInfo.priceRanges.push_back({
        .range = node["range"].as<uint32_t>(),
        .price = node["price"].as<int32_t>()});
    }
  }
}

} // anon namespace

void ItemRegistry::Clear()
{
  _items.clear();
  _packages.clear();
  _sets.clear();
}

void ItemRegistry::ReadConfig(const std::filesystem::path& configDir)
{
  const auto itemsRoot = YAML::LoadFile((configDir / "items.yaml").string());
  const auto packagesRoot = YAML::LoadFile((configDir / "packages.yaml").string());

  const auto collectionSection = itemsRoot["collection"];
  if (not collectionSection)
    throw std::runtime_error("Missing collection section in items.yaml");

  const auto packagesCollectionSection = packagesRoot["collection"];
  if (not packagesCollectionSection)
    throw std::runtime_error("Missing collection section in packages.yaml");

  Clear();

  for (const auto& itemSection : collectionSection)
  {
    Item item{
      .tid = itemSection["tid"].as<decltype(Item::tid)>(0),
      .type = static_cast<Item::Type>(
        itemSection["type"].as<uint32_t>()),
      .level = itemSection["level"].as<decltype(Item::level)>(0),
      .name = itemSection["name"].as<decltype(Item::name)>(""),
      .description = itemSection["description"].as<decltype(Item::description)>(decltype(Item::description){})};

    if (const auto prerequisiteLevelNode = itemSection["prerequisiteLevel"])
      item.prerequisiteLevel = prerequisiteLevelNode.as<uint8_t>();

    // Read ItemPartInfo

    // Read CharacterPartInfo
    if (const auto characterPartSection = itemSection["characterPartInfo"])
      ReadCharacterPartInfo(item.characterPartInfo.emplace(), characterPartSection);
    // Read MountPartInfo
    else if (const auto mountPartSection = itemSection["mountPartInfo"])
      ReadMountPartInfo(item.mountPartInfo.emplace(), mountPartSection);
    // Read MountPartSetInfo
    else if (const auto mountPartSetSection = itemSection["mountPartSetInfo"])
      ReadMountPartSetInfo(item.mountPartSetInfo.emplace(), mountPartSetSection);

    // Read ItemParameters

    // Read CareParameters
    if (const auto careParametersSection = itemSection["careParameters"])
      ReadCareParameters(item.careParameters.emplace(), careParametersSection);
    // Read CureParameters
    else if (const auto cureParametersSection = itemSection["cureParameters"])
      ReadCureParameters(item.cureParameters.emplace(), cureParametersSection);
    // Read FoodParameters
    else if (const auto foodParametersSection = itemSection["foodParameters"])
      ReadFoodParameters(item.foodParameters.emplace(), foodParametersSection);
    // Read PlayParameters
    else if (const auto playParametersSection = itemSection["playParameters"])
      ReadPlayParameters(item.playParameters.emplace(), playParametersSection);

    // Read ItemIndex
    if (const auto itemIndexSection = itemSection["itemIndex"])
    {
      item.itemIndex.category = itemIndexSection["category"].as<uint32_t>(0);
      item.itemIndex.subcategory = itemIndexSection["subcategory"].as<uint32_t>(0);
    }

    // Read ShopInfo
    if (const auto shopInfoSection = itemSection["shopInfo"])
      ReadShopInfo(item.shopInfo.emplace(), shopInfoSection);

    // Read MountAbility
    if (const auto mountAbilitySection = itemSection["mountAbility"])
    {
      auto& ma = item.mountAbility.emplace();
      ma.grade     = mountAbilitySection["grade"].as<uint32_t>(0);
      ma.agility   = mountAbilitySection["agility"].as<uint32_t>(0);
      ma.ambition  = mountAbilitySection["ambition"].as<uint32_t>(0);
      ma.courage   = mountAbilitySection["courage"].as<uint32_t>(0);
      ma.endurance = mountAbilitySection["endurance"].as<uint32_t>(0);
      ma.rush      = mountAbilitySection["rush"].as<uint32_t>(0);
    }

    _items.try_emplace(item.tid, item);
  }

  for (const auto& packageSection : packagesCollectionSection )
  {
    Package package{
      .packageId = packageSection["packageId"].as<decltype(Package::packageId)>(0),
      .packageName = packageSection["packageName"].as<decltype(Package::packageName)>(""),
      .count = packageSection["count"].as<decltype(Package::count)>(0),
      .itemName = packageSection["itemName"].as<decltype(Package::itemName)>(""),
      .tid = packageSection["tid"].as<decltype(Package::tid)>()
    };

    _packages.try_emplace(package.packageId, package);
  }

  // Load mount-equipment set bonuses. Optional: absence leaves the feature inert.
  const auto setsPath = configDir / "sets.yaml";
  if (std::filesystem::exists(setsPath))
  {
    const auto setsRoot = YAML::LoadFile(setsPath.string());
    const auto setsCollectionSection = setsRoot["collection"];
    if (not setsCollectionSection)
      throw std::runtime_error("Missing collection section in sets.yaml");

    for (const auto& setSection : setsCollectionSection)
    {
      SetItemInfo set{
        .setId = setSection["setId"].as<decltype(SetItemInfo::setId)>(0),
        .name = setSection["name"].as<decltype(SetItemInfo::name)>(""),
        .description = setSection["description"].as<decltype(SetItemInfo::description)>(""),
        .itemTids = setSection["itemTids"].as<decltype(SetItemInfo::itemTids)>(
          decltype(SetItemInfo::itemTids){}),
        .equipEffect = static_cast<SetEquipEffect>(
          setSection["equipEffect"].as<uint32_t>(0)),
        .equipEffectValue = setSection["equipEffectValue"].as<
          decltype(SetItemInfo::equipEffectValue)>(0)};

      if (not set.itemTids.empty())
        _sets.emplace_back(std::move(set));
    }
  }

  spdlog::info(
    "Item registry loaded {} items, {} packages and {} sets",
    _items.size(),
    _packages.size(),
    _sets.size());
}

std::optional<Item> ItemRegistry::GetItem(uint32_t tid) const
{
  const auto itemIter = _items.find(tid);
  if (itemIter == _items.cend())
    return std::nullopt;
  return itemIter->second;
}

const std::unordered_map<uint32_t, Item> ItemRegistry::GetItems()
{
  return _items;
}

std::optional<Package> ItemRegistry::GetPackage(uint32_t packageId)
{
  const auto packageIter = _packages.find(packageId);
  if (packageIter == _packages.cend())
    return std::nullopt;
  return packageIter->second;
}

std::unordered_map<uint32_t, Package> ItemRegistry::GetPackages()
{
  return _packages;
}

std::vector<const SetItemInfo*> ItemRegistry::GetActiveSets(
  const std::vector<uint32_t>& equippedTids) const
{
  std::vector<const SetItemInfo*> activeSets;
  for (const auto& set : _sets)
  {
    const bool allEquipped = std::ranges::all_of(
      set.itemTids,
      [&equippedTids](uint32_t tid)
      {
        return std::ranges::contains(equippedTids, tid);
      });

    if (allEquipped)
      activeSets.emplace_back(&set);
  }
  return activeSets;
}

} // namespace server::registry
