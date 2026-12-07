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

#ifndef ITEMREGISTRY_HPP
#define ITEMREGISTRY_HPP

#include <libserver/registry/Registry.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace server::registry
{

struct Item
{
  struct CharacterPartInfo
  {
    uint32_t characterId{};
    enum class Slot
    {
      None = 0,
      Hat = 1,
      Head = 2,
      Body = 16,
      Legs = 32,
      Suit = Body & Legs,
      Earrings = 64,
    } slot{Slot::None};
  };

  struct MountPartInfo
  {
    enum class Slot
    {
      None = 0,
      Saddle = 1,
      Horseshoe = 8,
      Protector = 16,
      Shield = 32,
    } slot{Slot::None};
  };

  struct MountPartSetInfo
  {
    uint32_t skinId{};
    uint32_t maneId{};
    uint32_t tailId{};
    uint32_t faceId{};
    uint32_t scale{};
    uint32_t legLength{};
    uint32_t legVolume{};
    uint32_t bodyLength{};
    uint32_t bodyVolume{};
    uint32_t emblemId{};
  };

  struct CareParameters
  {
    uint32_t cleanPoints{};
    uint32_t polishPoints{};
    enum class Part
    {
      Body = 0,
      Mane = 1,
      Tail = 2
    } parts;
  };

  struct CureParameters
  {
    uint32_t injury{};
  };

  struct FoodParameters
  {
    enum class FeedType
    {
      Unknown1 = 0,
      Unknown2 = 1
    } feedType{FeedType::Unknown1};
    uint32_t friendlinessPoints{};
    uint32_t plenitudePoints{};
    uint32_t preferenceType{};
  };

  struct PlayParameters
  {
    uint32_t friendlinessPoints{};
    uint32_t friendlinessPointsOnFailure{};
    uint32_t charmPoints{};
    uint32_t charmPointsOnFailure{};
    uint32_t minAttachment{};
    uint32_t maxAttachment{};
  };

  //! Classification from libconfig itemIndex (category/subcategory, e.g. 1/2, 2/3, 3/1)
  struct ItemIndex
  {
    //! 1=character part, 2=mount part, 3=item
    uint32_t category{};
    //! category-dependent slot/kind
    uint32_t subcategory{};
  };

  //! Server-side shop configuration (not in client libconfig)
  struct ShopInfo
  {
    bool isPurchasable{true};

    enum class MoneyType
    {
      Carrots = 0,
      Cash = 1,
    } moneyType{MoneyType::Carrots};

    //! Offer badge shown in the shop
    enum class GoodsType
    {
      Default = 0,
      New = 1,
      Limited = 2,
      Sale = 3,
      PCBang = 4,
    } goodsType{GoodsType::Default};

    struct PriceRange
    {
      //! item count, or duration in hours for temporary items
      uint32_t range{};
      int32_t price{};
    };

    std::vector<PriceRange> priceRanges{};
  };

  uint32_t tid{};

  enum class Type
  {
    Permanent = 0,
    Temporary = 1,
    Consumable = 2
  } type{Type::Permanent};

  uint32_t level{};
  std::optional<uint8_t> prerequisiteLevel{};

  std::string name;
  std::vector<std::string> description;
  ItemIndex itemIndex{};
  std::optional<ShopInfo> shopInfo{};

  //! Stats and grade from the libconfig MountMultiAbility table.
  struct MountAbility
  {
    uint32_t grade{};
    uint32_t agility{};
    //! "Ambitious" in libconfig
    uint32_t ambition{};
    //! "Rush" in libconfig (Control in-game)
    uint32_t courage{};
    uint32_t endurance{};
    //! "Inherent" in libconfig (Speed in-game)
    uint32_t rush{};
  };

  std::optional<CharacterPartInfo> characterPartInfo{};
  std::optional<MountPartInfo> mountPartInfo{};
  std::optional<MountPartSetInfo> mountPartSetInfo{};
  std::optional<MountAbility> mountAbility{};

  std::optional<CareParameters> careParameters{};
  std::optional<CureParameters> cureParameters{};
  std::optional<FoodParameters> foodParameters{};
  std::optional<PlayParameters> playParameters{};
};

struct Package
{
  uint32_t packageId{};
  std::string packageName{};
  uint32_t count{};
  std::string itemName{};
  uint32_t tid{};
};

//! The effect granted by wearing a complete mount-equipment set.
//! Mirrors the EquipEffect enum from the client SetItemInfo table.
enum class SetEquipEffect : uint32_t
{
  None = 0,
  //! Increased critical spell chance.
  CriticalSpellChance = 1,
  //! Passive magic gauge fills faster.
  PassiveGaugeFaster = 2,
  //! Magic gauge keeps filling while holding a spell.
  GaugeWhileHolding = 3,
};

//! A mount-equipment set and the bonus its full set grants.
struct SetItemInfo
{
  uint32_t setId{};
  std::string name;
  std::string description;
  //! Template IDs whose simultaneous equipping activates the set.
  std::vector<uint32_t> itemTids;
  SetEquipEffect equipEffect{SetEquipEffect::None};
  //! Currently unused
  uint32_t equipEffectValue{};
};

class ItemRegistry : public Registry
{
public:
  void ReadConfig(const std::filesystem::path& configPath) override;
  void Clear() override;

  [[nodiscard]] std::optional<Item> GetItem(uint32_t tid) const;
  [[nodiscard]] const std::unordered_map<uint32_t, Item> GetItems();
  [[nodiscard]] std::optional<Package> GetPackage(uint32_t packageId);
  [[nodiscard]] std::unordered_map<uint32_t, Package> GetPackages();

  //! Returns the sets fully satisfied by the given equipped template IDs.
  //! @param equippedTids Template IDs currently equipped by the racer.
  //! @returns Pointers to the matching set definitions (empty if none).
  [[nodiscard]] std::vector<const SetItemInfo*> GetActiveSets(
    const std::vector<uint32_t>& equippedTids) const;

private:
  std::unordered_map<uint32_t, Item> _items;
  std::unordered_map<uint32_t, Package> _packages;
  std::vector<SetItemInfo> _sets;
};

} // namespace server::registry

#endif // ITEMREGISTRY_HPP
