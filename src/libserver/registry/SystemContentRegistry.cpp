/**
 * Alicia Server - dedicated server software
 * Copyright (C) 2026 Story Of Alicia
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

#include "libserver/registry/SystemContentRegistry.hpp"

#include <spdlog/spdlog.h>
#include <yaml-cpp/yaml.h>
#include <fstream>

namespace server::registry
{

void SystemContentRegistry::Clear()
{
  _configPath.clear();
  _entries.clear();
}

void SystemContentRegistry::ReadConfig(const std::filesystem::path& configPath)
{
  if (not std::filesystem::exists(configPath))
    return;

  const auto root = YAML::LoadFile(configPath.string());
  if (not root.IsSequence())
    return;

  std::scoped_lock lock(_mutex);
  Clear();
  _configPath = configPath;

  for (const auto& node : root)
    {
      SystemEntry entry;
      entry.type = node["type"].as<uint32_t>();
      // Signed, some entries use -1 (e.g. "No snow" for the in-game weather).
      try
      {
        entry.value = node["value"].as<int32_t>();
      }
      catch (YAML::TypedBadConversion<int32_t>&)
      {
        entry.value = node["value"].as<bool>();
      }

      entry.name = node["name"].as<std::string>();
      entry.description = node["description"].as<std::string>();
      
      _entries.push_back(entry);
    }

  spdlog::info("System content registry loaded {} parameters", _entries.size());
}

void SystemContentRegistry::Save() const
{
  YAML::Node root;

  {
    std::scoped_lock lock(_mutex);
    for (const auto& entry : _entries)
    {
      YAML::Node node;
      node["type"] = entry.type;
      node["value"] = entry.value;
      node["name"] = entry.name;
      node["description"] = entry.description;

      root.push_back(node);
    }
  }

  std::ofstream fout(_configPath);
  fout << root;
}

std::optional<int32_t> SystemContentRegistry::GetValue(uint32_t type) const
{
  {
    std::scoped_lock lock(_mutex);
    const auto it = std::ranges::find_if(
      _entries,
      [type](const SystemEntry& entry)
      {
        return entry.type == type;
      });

    if (it != _entries.cend())
    {
      return it->value;
    }
  }

  return std::nullopt;
}

void SystemContentRegistry::SetValue(uint32_t type, int32_t value)
{
  {
    std::scoped_lock lock(_mutex);
    const auto it = std::find_if(
      _entries.begin(),
      _entries.end(),
      [type](const SystemEntry& entry)
      {
        return entry.type == type;
      });

    if (it != _entries.end())
    {
      it->value = value;
    }
    else
    {
      _entries.push_back({.type = type, .value = value});
    }
  }

  Save();
}

const std::unordered_map<uint32_t, uint32_t> SystemContentRegistry::GetSystemContent() const
{
  std::unordered_map<uint32_t, uint32_t> content{};
  
  std::scoped_lock lock(_mutex);
  for (const auto& entry : _entries)
  {
    content[entry.type] = entry.value;
  }

  return content;
}

} // namespace server::registry
