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

#ifndef TOWN_HPP
#define TOWN_HPP

#include <libserver/data/DataDefinitions.hpp>

#include <cstdint>
#include <format>
#include <string>

//! The town is a public ranch without an owner. Each of its channels is a ranch
//! instance keyed by a reserved UID which no character can have.
namespace server::town
{

//! UID of the first town channel.
constexpr data::Uid FirstChannelUid = 2'000'000'001;
//! Count of the town channels.
constexpr uint32_t ChannelCount = 5;

//! Whether the UID of a rancher is a town channel.
[[nodiscard]] constexpr bool IsTown(const data::Uid rancherUid)
{
  return rancherUid >= FirstChannelUid
    && rancherUid < FirstChannelUid + ChannelCount;
}

//! UID of a town channel.
//! @param channel Number of the channel, starting from 1.
[[nodiscard]] constexpr data::Uid GetChannelUid(const uint32_t channel)
{
  return FirstChannelUid + channel - 1;
}

//! Name of the town channel, for example `Town 1`.
[[nodiscard]] inline std::string GetName(const data::Uid townUid)
{
  return std::format("Town {}", townUid - FirstChannelUid + 1);
}

} // namespace server::town

#endif // TOWN_HPP
