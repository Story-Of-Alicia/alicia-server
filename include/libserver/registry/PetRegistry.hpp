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

#ifndef PETREGISTRY_HPP
#define PETREGISTRY_HPP

#include "libserver/data/DataDefinitions.hpp"
#include "libserver/registry/Registry.hpp"
#include "libserver/registry/RegistryDefinitions.hpp"

#include <filesystem>
#include <unordered_map>
#include <vector>

namespace server::registry
{

struct EggInfo
{
  //! The egg item TID (key in the registry).
  data::Tid tid{};
  //! A deck item ID of the egg.
  data::Tid deckItemId;
  //! A region this egg belongs to.
  Region region{Region::Unknown};
  //! Relative probability of obtaining this egg.
  uint32_t obtainRatio{};
  //! A time duration it takes the egg to hatch.
  data::Clock::duration hatchDuration{0};
  //! A vector of pets that can hatch from the egg.
  std::vector<data::Tid> hatchablePets;
  //! The egg level (1-4).
  uint32_t level{1};
};

struct PetInfo
{
  //! A pet ID.
  uint32_t petId{};
};

class PetRegistry final : public Registry
{
public:
  void ReadConfig(const std::filesystem::path& configPath) override;
  void Clear() override;

  EggInfo GetEggInfo(data::Tid eggItemTid);
  EggInfo GetEggInfoByDeckId(data::Tid deckItemId);
  PetInfo GetPetInfo(data::Tid petItemTid);
  //! Returns all eggs belonging to a given region.
  std::vector<EggInfo> GetEggsByRegion(Region region) const;
  //! Returns the chance (in percent, 0-100) of an egg spawning on the track.
  uint32_t GetEggSpawnChance() const;

private:
  //! Default chance (in percent) of an egg spawning on the track.
  static constexpr uint32_t DefaultEggSpawnChance = 50;

  uint32_t _eggSpawnChance{DefaultEggSpawnChance};
  std::unordered_map<data::Tid, EggInfo> _eggs;
  std::unordered_map<data::Tid, PetInfo> _pets;
};

} // namespace server::registry

#endif // PETREGISTRY_HPP
