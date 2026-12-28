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

#include "server/system/ChatSystem.hpp"

#include "server/ServerInstance.hpp"
#include "server/ranch/Town.hpp"
#include "Version.hpp"

#include <libserver/util/Util.hpp>

#include <charconv>
#include <cstdlib>
#include <limits>
#include <regex>
#include <format>

namespace server
{

namespace
{

constexpr std::string_view UserLine = "  - user: '{}'";
constexpr std::string_view CharacterLine = "    <font color=\"#AAAAAA\">(uid:{}) '{}', level {}</font>";
constexpr std::string_view NoCharacterLine = "    <font color=\"#FF0000\">no character</font>";

const std::regex MinutePattern(R"((\d+)m)");
const std::regex HourPattern(R"((\d+)h)");
const std::regex DayPattern(R"((\d+)d)");

std::chrono::seconds ExtractDuration(const std::string& argument)
{
  auto duration = std::chrono::seconds::zero();

  if (argument == "forever" || argument == "f")
  {
    duration = std::chrono::seconds::max();
  }
  else
  {
    std::smatch match;
    if (std::regex_search(argument, match, MinutePattern))
    {
      duration += std::chrono::minutes(std::stoi(match[1].str()));
    }
    if (std::regex_search(argument, match, HourPattern))
    {
      duration += std::chrono::hours(std::stoi(match[1].str()));
    }
    if (std::regex_search(argument, match, DayPattern))
    {
      duration += std::chrono::days(std::stoi(match[1].str()));
    }
  }

  return duration;
}

} // anon namespace

void CommandManager::RegisterCommand(
  const std::string& literal,
  Handler handler) noexcept
{
  _commands[literal] = handler;
}

std::vector<std::string> CommandManager::HandleCommand(
  const std::string& literal,
  data::Uid characterUid,
  const std::span<const std::string>& arguments) noexcept
{
  const auto commandIter = _commands.find(literal);
  if (commandIter == _commands.cend())
    return {"Unknown command"};

  try
  {
    return commandIter->second(arguments, characterUid);
  }
  catch (const std::exception& x)
  {
    spdlog::error("Exception executing command handler for '{}': {}", literal, x.what());
    return {"Server error, contact administrators."};
  }
}

ChatSystem::ChatSystem(ServerInstance& serverInstance)
  : _serverInstance(serverInstance)
{
  RegisterUserCommands();
  RegisterAdminCommands();
}

ChatSystem::~ChatSystem()
{
}

ChatSystem::ChatVerdict ChatSystem::ProcessChatMessage(
  data::Uid characterUid,
  const std::string& message)
{
  ChatVerdict verdict;

  // Get user instance to inquire about outstanding punishments
  const auto& userInstance = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
    characterUid);

  // If the message is a command process it.
  if (message.starts_with("//"))
  {
    verdict.commandVerdict = ProcessCommandMessage(
      characterUid, message.substr(2));
    return verdict;
  }

  // Check for any infractions preventing the user from chatting
  const auto& infractionVerdict = _serverInstance.GetInfractionSystem().CheckOutstandingPunishments(
    userInstance.userName);

  // Check if infraction verdict has an active chat prevention.
  if (infractionVerdict.mute.active)
  {
    verdict.isMuted = true;
    verdict.message = std::format(
      "You are chat muted until {:%Y-%m-%d %H:%M:%S} UTC.",
      std::chrono::time_point_cast<std::chrono::seconds>(
        infractionVerdict.mute.expiresAt));
    return verdict;
  }

  const auto moderationVerdict = _serverInstance.GetModerationSystem().Moderate(
    message);

  // Check  if the moderation verdict prevented the message.
  if (moderationVerdict.isPrevented)
  {
    verdict.isMuted = true;
    verdict.isPrevented = true;
    verdict.message = "Your message contains blocked words.";
    return verdict;
  }

  verdict.message = message;
  return verdict;
}

ChatSystem::CommandVerdict ChatSystem::ProcessCommandMessage(
  data::Uid characterUid,
  const std::string& message)
{
  CommandVerdict verdict;

  const auto command = util::TokenizeString(
    message, ' ');

  verdict.result = _commandManager.HandleCommand(
    command[0],
    characterUid,
    std::span(command.begin() + 1, command.end()));

  return verdict;
}

std::optional<data::Character::StaffRank> ChatSystem::GetStaffRank(
  const data::Uid characterUid)
{
  const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
    characterUid);
  if (not characterRecord)
    return std::nullopt;

  std::optional<data::Character::StaffRank> rank;
  characterRecord.Immutable([&rank](const data::Character& character)
  {
    // Only staff (any role other than User) carry a meaningful rank.
    if (character.role() != data::Character::Role::User
      && character.staffRank() != data::Character::StaffRank::None)
      rank = character.staffRank();
  });

  return rank;
}

void ChatSystem::RegisterUserCommands()
{
  // about command
  _commandManager.RegisterCommand(
    "about",
    [this](
      const std::span<const std::string>&,
      [[maybe_unused]] data::Uid characterUid) -> std::vector<std::string>
    {
      const std::string brandName = _serverInstance.GetSettings().general.brand;

      return {
        "Story of Alicia dedicated server software",
        " available under the GPL-2.0 license",
        "",
        "Running story-of-alicia/alicia-server",
        std::format("  v{}", BuildVersion),
        std::format("Hosted by:"),
        std::format("  {}", brandName)};
    });

  // help command
  _commandManager.RegisterCommand(
    "help",
    [](
      const std::span<const std::string>&,
      [[maybe_unused]] data::Uid characterUid) -> std::vector<std::string>
    {
      return {
        "Command are a subject of the prototype.",
        "For command reference, ask the community ",
        " or browse the code online.",
        " ",
        "Official user command reference:",
        " //about - Information about the server",
        " //create - Sends you to the character creator",
        " //online - Count of players",
        " //weather [on/off] - Toggles weather for you",
        " ",
        "Official admin command reference:",
        " //infraction - Infraction management",
        " //incognito - Toggles incognito mode for GMs",
        " //observer - Toggles observer mode for GMs, used to watch races",
        " //info - Info about users and characters",
        " //mod  - Moderation management",
        " //promote - Promotes user to staff (Admin only, needs passphrase)",
        " //demote - Demotes user to User role (Admin only)",
        " //notice - Sends notice to character",
        " //set - Sets exp/carrots (Admin only)",
        " ",
        "More commands available over at: ",
        " https://bruhvrum.github.io/registertest/commands"};
    });

  // create command
  _commandManager.RegisterCommand(
    "create",
    [this](
      const std::span<const std::string>&,
      data::Uid characterUid) -> std::vector<std::string>
    {
      _serverInstance.GetLobbyDirector().SetCharacterForcedIntoCreator(characterUid, true);
      return {
        "Once you restart your game,",
        " you'll enter the character creator.",
        "You may not change your name there,",
        " please use the dedicated item instead"};
    });

  // online command
  _commandManager.RegisterCommand(
    "online",
    [this](
      [[maybe_unused]] const std::span<const std::string>& arguments,
      [[maybe_unused]] data::Uid characterUid) -> std::vector<std::string>
    {
      std::vector<std::string> response;

      const auto& userInstances = _serverInstance.GetLobbyDirector().GetUsers();
      const auto userCount = userInstances.size();

      response.emplace_back() = std::format(
        "There's {} {} online.",
        userCount,
        userCount > 1 ? "players" : "player");

      return response;
    });

  // emblem command
  _commandManager.RegisterCommand(
    "emblem",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      // todo: temporary command while emblems are not persisted

      if (arguments.size() < 1)
        return {
          "Invalid command argument.",
          "(//emblem <ID>)"};

      const uint32_t emblemId = std::atoi(arguments[0].c_str());

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);
      characterRecord.Mutable([emblemId](data::Character& character)
        {
          character.appearance.emblemId = emblemId;
        });

      return {std::format("Set your emblem, restart your game.")};
    });

  // voice command
  _commandManager.RegisterCommand(
    "voice",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      // todo: temporary command until there is a way to change voices

      if (arguments.size() < 1)
        return {
          "Invalid command argument.",
          "(//voice <1/2/3>)"};

      const uint32_t voiceId = std::atoi(arguments[0].c_str());

      if (voiceId < 1 || voiceId > 3)
        return {
          "Invalid voice ID.",
          "(//voice <1/2/3>)"};

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);
      characterRecord.Mutable([voiceId](data::Character& character)
        {
          if (character.parts.modelId() != 20)
          {
            character.appearance.voiceId() = voiceId;
          }
          else
          {
            // female modelId has voiceIds 4,5,6 so add 3
            character.appearance.voiceId() = voiceId + 3;
          }
        });

      return {std::format("Your voice was changed, restart your game.")};
    });

  // weather command
  _commandManager.RegisterCommand(
    "weather",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      // No argument toggles the preference, "on"/"off" sets it explicitly.
      std::optional<bool> requestedState;
      if (not arguments.empty())
      {
        if (arguments[0] == "on")
          requestedState = true;
        else if (arguments[0] == "off")
          requestedState = false;
        else
          return {
            "Invalid command argument.",
            "(//weather [on/off])"};
      }

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);
      if (not characterRecord)
        return {"Your character is unavailable."};

      bool weatherEnabled = true;
      bool failed = false;
      characterRecord.Mutable(
        [this, &requestedState, &weatherEnabled, &failed](data::Character& character)
        {
          const auto settingsRecord = character.settingsUid() != data::InvalidUid
            ? _serverInstance.GetDataDirector().GetSettings(character.settingsUid())
            : _serverInstance.GetDataDirector().CreateSettings();

          if (not settingsRecord)
          {
            failed = true;
            return;
          }

          settingsRecord.Mutable(
            [&character, &requestedState, &weatherEnabled](data::Settings& settings)
            {
              settings.weatherEnabled() = requestedState.value_or(
                not settings.weatherEnabled());
              weatherEnabled = settings.weatherEnabled();

              if (character.settingsUid() == data::InvalidUid)
                character.settingsUid = settings.uid();
            });
        });

      if (failed)
        return {"Failed to update your settings, try again later."};

      // Apply to the ranch weather right away.
      _serverInstance.GetLobbyDirector().NotifyWeatherPreference(characterUid);

      return {std::format(
        "Weather is now {}.",
        weatherEnabled ? "enabled" : "disabled")};
    });

  // horse command
  _commandManager.RegisterCommand(
    "horse",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      // todo: development command, to be removed

      // Horse manipulation is Admin-only.
      const auto rank = GetStaffRank(characterUid);
      if (not rank || *rank < data::Character::StaffRank::Admin)
        return {"Only Admin-rank staff can use this command."};

      if (arguments.size() < 1)
        return {
          "Invalid command sub-literal.",
          "(//horse <appearance/parts/potential/randomize>)"};

      const auto& subLiteral = arguments[0];
      auto mountUid = data::InvalidUid;

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);

      if (subLiteral == "parts")
      {
        if (arguments.size() < 5)
          return {
            "Invalid command arguments.",
            "(//horse parts <skinId> <faceId> <maneId> <tailId>)"};

        data::Horse::Parts parts{
          .skinTid = static_cast<uint32_t>(std::atoi(arguments[1].c_str())),
          .faceTid = static_cast<uint32_t>(std::atoi(arguments[2].c_str())),
          .maneTid = static_cast<uint32_t>(std::atoi(arguments[3].c_str())),
          .tailTid = static_cast<uint32_t>(std::atoi(arguments[4].c_str()))};

        characterRecord.Immutable([this, &mountUid, &parts](const data::Character& character)
          {
            _serverInstance.GetDataDirector().GetHorseCache().Get(character.mountUid())->Mutable([&parts](data::Horse& horse)
              {
                if (parts.faceTid() != 0)
                  horse.parts.faceTid() = parts.faceTid();
                if (parts.maneTid() != 0)
                  horse.parts.maneTid() = parts.maneTid();
                if (parts.skinTid() != 0)
                  horse.parts.skinTid() = parts.skinTid();
                if (parts.tailTid() != 0)
                  horse.parts.tailTid() = parts.tailTid();
              });

            mountUid = character.mountUid();
          });

        // todo: fix the broadcast
        // BroadcastUpdateMountInfoNotify(clientContext.characterUid, clientContext.visitingRancherUid, mountUid);
        return {
          "Parts set!",
          "Restart the client."};
      }

      if (subLiteral == "appearance")
      {
        if (arguments.size() < 6)
          return {
            "Invalid command arguments.",
            "(//horse appearance <scale> <legLength> <legVolume> <bodyLength> <bodyVolume>)"};
        const data::Horse::Appearance appearance{
          .scale = static_cast<uint32_t>(std::atoi(arguments[1].c_str())),
          .legLength = static_cast<uint32_t>(std::atoi(arguments[2].c_str())),
          .legVolume = static_cast<uint32_t>(std::atoi(arguments[3].c_str())),
          .bodyLength = static_cast<uint32_t>(std::atoi(arguments[4].c_str())),
          .bodyVolume = static_cast<uint32_t>(std::atoi(arguments[5].c_str()))};

        characterRecord.Immutable(
          [this, &mountUid, &appearance](
            const data::Character& character)
          {
            _serverInstance.GetDataDirector().GetHorseCache().Get(character.mountUid())->Mutable([&appearance](data::Horse& horse)
              {
                if (appearance.scale() != 0)
                  horse.appearance.scale() = appearance.scale();
                if (appearance.legLength() != 0)
                  horse.appearance.legLength() = appearance.legLength();
                if (appearance.legVolume() != 0)
                  horse.appearance.legVolume() = appearance.legVolume();
                if (appearance.bodyLength() != 0)
                  horse.appearance.bodyLength() = appearance.bodyLength();
                if (appearance.bodyVolume() != 0)
                  horse.appearance.bodyVolume() = appearance.bodyVolume();
              });
            mountUid = character.mountUid();
          });

        // todo: fix the broadcast
        // BroadcastUpdateMountInfoNotify(clientContext.characterUid, clientContext.visitingRancherUid, mountUid);
        return {
          "Appearance set!",
          "Restart the client."};
      }

      if (subLiteral == "potential")
      {
        if (arguments.size() > 1 && arguments[1] == "random")
        {
          characterRecord.Immutable(
            [this](const data::Character& character)
            {
              _serverInstance.GetDataDirector().GetHorse(character.mountUid()).Mutable([this](data::Horse& horse)
                {
                  _serverInstance.GetHorseRegistry().GiveHorseRandomPotential(
                    horse.potential);
                });
            });
        }
        else if (arguments.size() > 3)
        {
          const auto& type = static_cast<uint8_t>(std::atoi(arguments[1].c_str()));
          const auto& level = static_cast<uint8_t>(std::atoi(arguments[2].c_str()));
          const auto& value = static_cast<uint8_t>(std::atoi(arguments[3].c_str()));

          // Table MountPotentialInfo has all but index 12
          // Valid range: 0 < type < 16
          constexpr uint8_t InvalidPotential = 12;
          if (type == InvalidPotential || type > 15 || type < 1)
            return {"Invalid horse potential type, range 1-15 (except 12)"};

          characterRecord.Immutable(
            [this, &type, &level, &value](
              const data::Character& character)
            {
              _serverInstance.GetDataDirector().GetHorse(character.mountUid()).Mutable([&type, &level, &value](data::Horse& horse)
                {
                  horse.potential.type = type;
                  horse.potential.level = level;
                  horse.potential.value = value;
                });
            });
        }
        else
        {
          return {
            "Invalid command arguments.",
            "(//horse potential random)",
            "(//horse potential <type> <level> <value>)"};
        }

        return {"Horse potential set",
          "Restart the client."};
      }

      if (subLiteral == "randomize")
      {
        characterRecord.Immutable([this, &mountUid](const data::Character& character)
          {
            _serverInstance.GetDataDirector().GetHorseCache().Get(character.mountUid())->Mutable([this](data::Horse& horse)
              {
                _serverInstance.GetHorseRegistry().BuildRandomHorse(
                  horse.parts, horse.appearance);
              });
            mountUid = character.mountUid();
          });

        // todo: fix the broadcast
        return {"Appearance and parts randomized!",
          "Restart the client."};
      }

      if (subLiteral == "reset")
      {
        characterRecord.Immutable([this](const data::Character& character)
          {
            _serverInstance.GetDataDirector().GetHorse(character.mountUid()).Mutable([](data::Horse& horse)
              {
                horse.stats.agility() = 0;
                horse.stats.ambition() = 0;
                horse.stats.courage() = 0;
                horse.stats.endurance() = 0;
                horse.stats.rush() = 0;

                horse.growthPoints() = 150;
              });
          });

        return {"Horse stats reset and growth points reverted!",
          "Restart the client."};
      }

      if (subLiteral == "tendency")
      {
        if (arguments.size() < 2)
          return {
            "Invalid command arguments.",
            "(//horse tendency <1-6>)"};

        const auto tendencyValue = static_cast<uint8_t>(std::atoi(arguments[1].c_str()));
        if (tendencyValue < 1 || tendencyValue > 6)
          return {
            "Invalid tendency value.",
            "(//horse tendency <1-6>)"};

        characterRecord.Immutable([this, &tendencyValue](const data::Character& character)
          {
            _serverInstance.GetDataDirector().GetHorse(character.mountUid()).Mutable([&tendencyValue](data::Horse& horse)
              {
                horse.tendency() = tendencyValue;
              });
          });

        return {"Horse tendency set",
          "Restart the client."};
      }

      return {"Unknown sub-literal"};
    });

  // give command
  _commandManager.RegisterCommand(
    "give",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      if (arguments.size() < 1)
        return {
          "Invalid command sub-literal.",
          " (//give <item/preset/carrots>)"};

      const auto& subLiteral = arguments[0];
      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);

      if (subLiteral == "item")
      {
        // Any staff member.
        const auto rank = GetStaffRank(characterUid);
        if (not rank)
        {
          return {
            "You don't have permission to use this command.",
            "Use shop to obtain items."};
        }

        if (arguments.size() < 3)
        {
          return {
            "give item",
            "  <tid>",
            "  <count or duration>",
            "    - Optional parameter.",
            "    - Duration as XXmXXhXXd or (f)orever.",};
        }

        const data::Uid itemTid = std::atoi(arguments[1].c_str());

        const auto itemTemplate = _serverInstance.GetItemRegistry().GetItem(itemTid);
        if (not itemTemplate)
        {
          return {std::format("Item '{}' not in the item registry", itemTid)};
        }

        if (itemTid >= 99000 && itemTid <= 99200)
        {
          return {"Please give yourself eggs to hatch pets."};
        }

        int32_t itemCount = 1;
        std::chrono::seconds itemDuration = std::chrono::seconds::zero();

        if (arguments.size() > 2)
        {
          if (itemTemplate->type == registry::Item::Type::Temporary)
          {
            itemDuration = ExtractDuration(arguments[2]);
          }
          else
          {
            itemCount = std::atoi(arguments[2].c_str());
            if (itemCount < 1)
            {
              return {"Invalid item count"};
            }
          }
        }

        size_t inventoryItemCount{0};
        size_t storedGiftCount{0};
        characterRecord.Immutable(
          [&inventoryItemCount, &storedGiftCount](const data::Character& character)
          {
            storedGiftCount = character.gifts().size();
            inventoryItemCount = character.inventory().size();
          });

        if (storedGiftCount > 32)
        {
          return {"You have too many unclaimed gifts."};
        }

        // Create the stored item.
        auto giftUid = data::InvalidUid;

        const auto storedItem = _serverInstance.GetDataDirector().CreateStorageItem();
        if (not storedItem)
        {
          return {"Server error.", "Please contact the administrators."};
        }

        storedItem.Mutable(
          [&itemTemplate, &giftUid, itemCount, itemDuration, itemTid](data::StorageItem& storageItem)
          {
            storageItem.items().emplace_back(data::StorageItem::Item{
              .tid = itemTid,
              .count = static_cast<uint32_t>(itemCount),
              .duration = itemDuration});
            storageItem.sender() = "System";

            storageItem.message() = std::format("{}x Item '{}'", itemCount, itemTemplate->name);
            storageItem.createdAt() = data::Clock::now();

            giftUid = storageItem.uid();
          });

        // Add the stored item as a gift.
        characterRecord.Mutable([giftUid](data::Character& character)
          {
            character.gifts().emplace_back(giftUid);
          });

        _serverInstance.GetRanchDirector().SendStorageNotification(
          characterUid, protocol::AcCmdCRRequestStorage::Category::Gifts);

        return {
          "Item stored in your gift storage.",
          "Check your inventory!"};
      }
      else if (subLiteral == "preset")
      {
        // Admin-only.
        const auto rank = GetStaffRank(characterUid);
        if (not rank || *rank < data::Character::StaffRank::Admin)
          return {"Only Admin-rank staff can use this command."};

        // //give preset <care> [<count>]
        if (arguments.size() < 2)
          return {
            "Invalid command arguments.",
            "(//give preset <all|feed|clean|play|cure|construct> [<count>])"};

        const auto selectedPreset = arguments[1];
        int32_t itemCount = 1;
        // Check if <count> is supplied
        if (arguments.size() > 2)
          itemCount = std::atoi(arguments[2].c_str());

        if (itemCount < 1)
        {
          return {"Invalid item count"};
        }

        std::map<std::string, std::vector<data::Tid>> presets{
          {"feed", {41001, 41002, 41003, 41004, 41005, 41006, 41007}},
          {"clean", {40002, 41008, 41009}},
          {"play", {42001, 42002}},
          {"cure", {44001, 44002, 44003, 44004, 44005, 44006}},
          {"construct", {45001, 46018, 45004}}};

        std::vector<data::Tid> selectedItems{};
        if (selectedPreset == "all")
        {
          // Add all items from the entire preset range
          for (const auto& preset : presets | std::views::values)
          {
            selectedItems.insert(
              selectedItems.end(),
              preset.begin(),
              preset.end());
          }
        }
        else if (presets.contains(selectedPreset))
        {
          // Pick from presets list
          selectedItems = presets[selectedPreset];
        }
        else
        {
          // Preset not found
          return {"Unknown preset"};
        }

        // Create the stored item.
        auto giftUid = data::InvalidUid;

        const auto storedItem = _serverInstance.GetDataDirector().CreateStorageItem();
        if (not storedItem)
        {
          return {"Server error.", "Please contact the administrators."};
        }

        storedItem.Mutable(
          [&selectedItems, &giftUid](data::StorageItem& storageItem)
          {
            for (const data::Tid& itemTid : selectedItems)
            {
              storageItem.items().emplace_back(data::StorageItem::Item{
                .tid = itemTid,
                .count = 100,
                .duration = std::chrono::days(10)});
            }

            storageItem.sender() = "System";

            storageItem.message() = "Preset";
            storageItem.createdAt() = data::Clock::now();

            giftUid = storageItem.uid();
          });

        // Add the stored item as a gift.
        characterRecord.Mutable([giftUid](data::Character& character)
          {
            character.gifts().emplace_back(giftUid);
          });

        return {
          "Preset stored in your gift storage.",
          "Check your inventory!"};
      }
      else if (subLiteral == "horse")
      {
        // Giving horses is Admin-only.
        const auto rank = GetStaffRank(characterUid);
        if (not rank || *rank < data::Character::StaffRank::Admin)
          return {"Only Admin-rank staff can use this command.",
            "Go breed some horses!"};

        // Check if character has max amount of horses
        auto horseCount = 0;
        auto horseSlotCount = 0;
        characterRecord.Immutable(
          [&horseCount, &horseSlotCount](const data::Character& character)
          {
            // Mount + horses (if any)
            horseCount = static_cast<uint32_t>(character.horses().size()) + 1;
            horseSlotCount = character.horseSlotCount();
          });

        constexpr uint8_t MaxHorsePerCharacter = 10;
        if (horseCount >= MaxHorsePerCharacter)
          return {"You already have max amount of horses in your inventory."};

        auto horseUid = data::InvalidUid;
        const auto& horseRecord = _serverInstance.GetDataDirector().CreateHorse();

        if (not horseRecord)
        {
          return {"Server error.", "Please contact the administrators."};
        }

        horseRecord.Mutable(
          [this, &horseUid](data::Horse& horse)
          {
            // Prepare new horse with initial values
            const auto now = data::Clock::now();

            horse.tid() = 20002;
            horse.dateOfBirth() = now;
            horse.mountCondition.stamina = 3500;
            horse.mountCondition.boredom = HorseSystem::MaxBoredom;
            horse.mountCondition.lastDailyCareTick = now;
            horse.growthPoints() = 150;
            horse.clazz = 1;
            horse.tendency() = 1;
            horse.grade = 1;

            // Give horse random parts and appearance
            _serverInstance.GetHorseRegistry().BuildRandomHorse(
              horse.parts,
              horse.appearance);

            horseUid = horse.uid();
          });

        characterRecord.Mutable(
          [&horseUid](data::Character& character)
          {
            // Increment horse slot count if we can
            if (character.horseSlotCount() <= MaxHorsePerCharacter)
              character.horseSlotCount() += 1;

            // Add new horse to character
            character.horses().emplace_back(horseUid);
          });

        _serverInstance.GetRanchDirector().AddRanchHorse(characterUid, horseUid);

        return {"A new horse has been added to your inventory.", "Restart your game for the changes to apply."};
      }
      else if (subLiteral == "carrots")
      {
        // Only allow Admin-rank staff to use this subcommand.
        const auto rank = GetStaffRank(characterUid);
        if (not rank)
          return {"You don't have permission to use this command."};

        if (*rank < data::Character::StaffRank::Admin)
          return {"Only Admin-rank staff can use this command."};

        if (arguments.size() < 2)
          return {
            "Invalid command arguments.",
            "(//give carrots <count>)"};

        const int32_t carrotCount = std::atoi(arguments[1].c_str());

        // Create the storage item.
        auto giftUid = data::InvalidUid;
        const auto storedItem = _serverInstance.GetDataDirector().CreateStorageItem();
        if (not storedItem)
        {
          return {"Server error.", "Please contact the administrators."};
        }

        storedItem.Mutable([&giftUid, carrotCount](data::StorageItem& storageItem)
          {
            storageItem.carrots() = carrotCount;
            storageItem.sender() = "System";

            storageItem.message() = std::format("Carrots: {}", carrotCount);

            storageItem.createdAt() = data::Clock::now();
            giftUid = storageItem.uid();
          });

        // Add the stored item as a gift.
        characterRecord.Mutable([giftUid](data::Character& character)
          {
            character.gifts().emplace_back(giftUid);
          });

        _serverInstance.GetRanchDirector().SendStorageNotification(
          characterUid, protocol::AcCmdCRRequestStorage::Category::Gifts);

        return {
          "Carrots stored in your gift storage.",
          "Check your inventory!"};
      }

      return {"Unknown sub-literal"};
    });
}

void ChatSystem::RegisterAdminCommands()
{
  // users command
  _commandManager.RegisterCommand(
    "users",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRank = GetStaffRank(characterUid);
      if (not invokerRank)
        return {};

      // todo: implement only local check
      bool onlyLocal = false;
      if (arguments.size() > 0)
      {
        onlyLocal = arguments[0] == "local";
      }

      std::vector<std::string> userList;

      const auto& userInstances = _serverInstance.GetLobbyDirector().GetUsers();
      userList.emplace_back(std::format("Users ({}):", userInstances.size()));

      for (const auto& userInstance : userInstances | std::views::values)
      {
        userList.emplace_back(std::format(
          UserLine,
          userInstance.userName));

        const auto userRecord = _serverInstance.GetDataDirector().GetUser(
          userInstance.userName);
        if (userRecord)
        {
          auto onlineCharacterUid{data::InvalidUid};
          userRecord.Immutable([&onlineCharacterUid](const data::User& user)
            {
              onlineCharacterUid = user.characterUid();
            });

          const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
            onlineCharacterUid);
          if (characterRecord)
          {
            characterRecord.Immutable([&userList](const data::Character& character)
              {
                userList.emplace_back(std::format(
                  CharacterLine,
                  character.uid(),
                  character.name(),
                  character.level()));
              });
          }
          else
          {
            userList.emplace_back(std::format(
              NoCharacterLine));
          }
        }
      }

      return userList;
    });

  // notice command
  _commandManager.RegisterCommand(
    "notice",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRank = GetStaffRank(characterUid);
      if (not invokerRank)
        return {};

      if (arguments.size() < 2)
      {
        return {"notice",
          "  [character UID]",
          "  - Specify 0 to send to all"
          "  [message]"};
      }

      std::string message;
      for (const auto& word : arguments.subspan(1))
      {
        message += word;
        message += " ";
      }

      const data::Uid specifiedCharacterUid = std::atoi(arguments[0].data());
      if (specifiedCharacterUid != data::InvalidUid)
      {
        const auto onlineCharacterRecord = _serverInstance.GetDataDirector().GetCharacter(
          specifiedCharacterUid);
        if (not onlineCharacterRecord)
        {
          return {"Character unavailable or offline"};
        }

        _serverInstance.GetLobbyDirector().NotifyCharacter(specifiedCharacterUid, message);
        return {"Notice sent to character"};
      }

      for (const auto& userInstance : _serverInstance.GetLobbyDirector().GetUsers() | std::views::values)
      {
        _serverInstance.GetLobbyDirector().NotifyCharacter(userInstance.characterUid, message);
      }
      return {"Notice sent to all characters"};
    });

  // promote command
  _commandManager.RegisterCommand(
    "promote",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid invokerCharacterUid) -> std::vector<std::string>
    {
      // Only Admin-rank staff may promote, and only with the configured passphrase.
      const auto invokerRank = GetStaffRank(invokerCharacterUid);
      if (not invokerRank)
        return {};

      if (*invokerRank < data::Character::StaffRank::Admin)
        return {"Only Admin-rank staff can promote users."};

      if (arguments.size() < 3)
        return {
          "//promote [user name] [trial/mod/admin] [passphrase]"};

      const auto& userName = arguments[0];
      const auto& rankArgument = arguments[1];
      const auto& passphrase = arguments[2];

      // The passphrase is a second factor: a compromised admin account cannot
      // promote without also knowing the server-side passphrase.
      const std::string& configuredPassphrase =
        _serverInstance.GetSettings().general.promotePassphrase;
      if (configuredPassphrase.empty())
        return {"Promotion is disabled: no passphrase is configured on the server."};

      if (passphrase != configuredPassphrase)
        return {"Incorrect passphrase."};

      data::Character::StaffRank grantedRank;
      if (rankArgument == "trial" || rankArgument == "t")
        grantedRank = data::Character::StaffRank::Trial;
      else if (rankArgument == "mod" || rankArgument == "moderator" || rankArgument == "m")
        grantedRank = data::Character::StaffRank::Moderator;
      else if (rankArgument == "admin" || rankArgument == "a")
        grantedRank = data::Character::StaffRank::Admin;
      else
        return {"Invalid rank. Use one of: trial, mod, admin"};

      const auto userRecord = _serverInstance.GetDataDirector().GetUser(
        userName);
      if (not userRecord)
      {
        return {
          std::format("Either the user '{}' does not exist ", userName),
          "or is being loaded.",
          "Try again later."};
      }

      auto characterUid = data::InvalidUid;

      userRecord.Immutable([&characterUid](const data::User& user)
        {
          characterUid = user.characterUid();
        });

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);
      if (not characterRecord)
      {
        return {std::format("User '{}' does not have a character", userName)};
      }

      std::string characterName;
      characterRecord.Mutable([&characterName, grantedRank](data::Character& character)
      {
        character.role() = data::Character::Role::GameMaster;
        character.staffRank() = grantedRank;
        characterName = character.name();
      });

      const auto rankName =
        grantedRank == data::Character::StaffRank::Trial ? "Trial"
        : grantedRank == data::Character::StaffRank::Moderator ? "Moderator"
        : "Admin";

      const auto invokerUserName =
        _serverInstance.GetLobbyDirector().GetUserByCharacterUid(invokerCharacterUid).userName;
      spdlog::info("Admin {} promoted user '{}' ({}) to {} staff",
        invokerUserName,
        userName,
        characterName,
        rankName);

      return {std::format("User '{}' ({}) promoted to {} staff", userName, characterName, rankName)};
    });

  // demote command
  _commandManager.RegisterCommand(
    "demote",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid invokerCharacterUid) -> std::vector<std::string>
    {
      // Only Admin-rank staff may demote.
      const auto invokerRank = GetStaffRank(invokerCharacterUid);
      if (not invokerRank)
        return {};

      if (*invokerRank < data::Character::StaffRank::Admin)
        return {"Only Admin-rank staff can demote users."};

      if (arguments.empty())
        return {"Specify user name"};

      const auto& userName = arguments[0];

      const auto userRecord = _serverInstance.GetDataDirector().GetUser(
        userName);
      if (not userRecord)
      {
        return {
          std::format("Either the user '{}' does not exist ", userName),
          "or is being loaded.",
          "Try again later."};
      }

      auto characterUid = data::InvalidUid;

      userRecord.Immutable([&characterUid](const data::User& user)
        {
          characterUid = user.characterUid();
        });

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        characterUid);
      if (not characterRecord)
      {
        return {std::format("User '{}' does not have a character", userName)};
      }

      std::string characterName;
      characterRecord.Mutable([&characterName](data::Character& character)
      {
        character.role() = data::Character::Role::User;
        character.staffRank() = data::Character::StaffRank::None;
        characterName = character.name();
      });

      return {std::format("User '{}' ({}) demoted to user", userName, characterName)};
    });

  // infraction command
  const auto infractionHandler = [this](
                                   const std::span<const std::string>& arguments,
                                   data::Uid characterUid) -> std::vector<std::string>
  {
    const auto invokerRank = GetStaffRank(characterUid);
    if (not invokerRank)
      return {};

    if (arguments.empty())
      return {"(i)nfraction",
        "  [(a)dd/(r)emove/(l)ist]"};

    const std::string& subLiteral = arguments[0];

    if (subLiteral == "add" || subLiteral == "a")
    {
      if (arguments.size() < 4)
      {
        return {
          "infraction add",
          "  [user name]",
          "  [none/(m)ute/(b)an]",
          "  [duration (XXmXXhXXd or forever)]",
          "  [optional: description]"};
      }

      // Get the user name argument.
      const std::string userName = arguments[1];

      // Validate that the user exists.
      if (_serverInstance.GetDataDirector().GetDataSource().IsUserNameUnique(
            userName))
      {
        return {
          std::format(
            "User '{}' does not exist",
            userName)};
      }

      // Get the user record.
      const auto userRecord = _serverInstance.GetDataDirector().GetUserCache().Get(
        userName);
      if (not userRecord)
      {
        return {
          std::format(
            "User '{}' not momentarily unavailable",
            userName),
          "Try again later."};
      }

      // Get the infraction type argument.
      const std::string& typeArgument = arguments[2];
      data::Infraction::Punishment punishmentType;
      if (typeArgument == "mute" || typeArgument == "m")
        punishmentType = data::Infraction::Punishment::Mute;
      else if (typeArgument == "ban" || typeArgument == "b")
        punishmentType = data::Infraction::Punishment::Ban;
      else
        punishmentType = data::Infraction::Punishment::None;

      // Get the infraction duration argument.
      const std::string& durationArgument = arguments[3];
      auto duration = ExtractDuration(durationArgument);

      if (duration == data::Clock::duration::zero())
      {
        return {"Invalid duration, format example: 20m10h1d or forever"};
      }

      // Trial staff may only issue temporary bans of up to 30 days.
      // Mutes and "none" records are unrestricted for all ranks.
      if (punishmentType == data::Infraction::Punishment::Ban && *invokerRank < data::Character::StaffRank::Moderator)
      {
        constexpr auto MaxTrialBan = std::chrono::days(30);
        if (duration == std::chrono::seconds::max() || duration > MaxTrialBan)
        {
          return {
            "Trial staff can only issue temporary bans up to 30 days.",
            "Ask a Moderator or Admin for longer bans."};
        }
      }

      std::string description;
      if (arguments.size() > 4)
      {
        for (const std::string& word : arguments.subspan(4))
        {
          description += word;
          description += " ";
        }
      }

      auto infractionUid{data::InvalidUid};
      const auto infractionRecord = _serverInstance.GetDataDirector().CreateInfraction();
      infractionRecord.Mutable(
        [&infractionUid, punishmentType, duration, description](
          data::Infraction& infraction)
        {
          infraction.punishment = punishmentType;
          infraction.duration = duration;
          infraction.description = description;
          infraction.createdAt = data::Clock::now();

          infractionUid = infraction.uid();
        });

      auto userCharacterUid{data::InvalidUid};
      userRecord->Mutable([infractionUid, &userCharacterUid](data::User& user)
        {
          user.infractions().emplace_back(infractionUid);

          userCharacterUid = user.characterUid();
        });

      if (punishmentType == data::Infraction::Punishment::Ban)
      {
        _serverInstance.GetLobbyDirector().DisconnectCharacter(userCharacterUid);
        _serverInstance.GetRanchDirector().Disconnect(userCharacterUid);
        _serverInstance.GetRaceDirector().DisconnectCharacter(userCharacterUid);
      }
      else if (punishmentType == data::Infraction::Punishment::Mute)
      {
        _serverInstance.GetLobbyDirector().MuteCharacter(userCharacterUid, data::Clock::now() + duration);
      }

      return {std::format("Infraction added to '{}'", userName)};
    }
    else if (subLiteral == "remove" || subLiteral == "r")
    {
      if (arguments.size() < 3)
      {
        return {"infraction remove",
          "  [user name]",
          "  [infraction UID]"};
      }

      // Get the user name argument.
      const std::string& userName = arguments[1];

      // Validate that the user exists.
      if (_serverInstance.GetDataDirector().GetDataSource().IsUserNameUnique(
            userName))
      {
        return {
          std::format(
            "User '{}' does not exist",
            userName)};
      }

      // Get the user record.
      const auto userRecord = _serverInstance.GetDataDirector().GetUserCache().Get(
        userName);
      if (not userRecord)
      {
        return {
          std::format(
            "User '{}' not momentarily unavailable",
            userName),
          "Try again later."};
      }

      const data::Uid infractionUid = std::atol(arguments[2].c_str());
      bool hasInfraction = false;

      userRecord->Mutable([infractionUid, &hasInfraction](data::User& user)
        {
          hasInfraction = std::ranges::contains(user.infractions(), infractionUid);

          if (hasInfraction)
          {
            const auto range = std::ranges::remove(user.infractions(), infractionUid);
            user.infractions().erase(range.begin(), range.end());
          }
        });

      if (not hasInfraction)
        return {std::format("No such infraction for user '{}'", userName)};

      return {std::format("Infraction removed from '{}'", userName)};
    }
    else if (subLiteral == "list" || subLiteral == "l")
    {
      if (arguments.size() < 2)
      {
        return {"infraction list",
          "  [user name]"};
      }

      // Get the user name argument.
      const std::string& userName = arguments[1];

      // Validate that the user exists.
      if (_serverInstance.GetDataDirector().GetDataSource().IsUserNameUnique(
            userName))
      {
        return {
          std::format(
            "User '{}' does not exist",
            userName)};
      }

      // Get the user record.
      const auto userRecord = _serverInstance.GetDataDirector().GetUserCache().Get(
        userName);
      if (not userRecord)
      {
        return {
          std::format(
            "User '{}' not momentarily unavailable",
            userName),
          "Try again later."};
      }

      std::vector<std::string> list;
      list.emplace_back(std::format("Infractions of '{}':", userName));

      userRecord->Immutable([this, &list](const data::User& user)
        {
          const auto infractionRecords = _serverInstance.GetDataDirector().GetInfractionCache().Get(
            user.infractions());
          if (not infractionRecords)
          {
            list.emplace_back("Infractions unavailable");
            return;
          }

          for (const auto& infractionRecord : *infractionRecords)
          {
            infractionRecord.Immutable([&list](const data::Infraction& infraction)
              {
                list.emplace_back(std::format(
                  " - UID: #{} - {}", infraction.uid(), infraction.description()));

                std::string type;
                if (infraction.punishment() == data::Infraction::Punishment::None)
                  type = "none";
                else if (infraction.punishment() == data::Infraction::Punishment::Mute)
                  type = "<font color=\"#FF0000\">mute</font>";
                else if (infraction.punishment() == data::Infraction::Punishment::Ban)
                  type = "<font color=\"#FF0000\">ban</font>";

                list.emplace_back(std::format(
                  "   punishment: {}", type));

                const bool isForever = infraction.duration() == std::chrono::seconds::max();
                if (isForever)
                {
                  list.emplace_back("   expires: <font color=\"#FF0000\">never</font>");
                }
                else
                {
                  const auto expires = infraction.createdAt() + infraction.duration();

                  const std::chrono::year_month_day date{
                    std::chrono::floor<std::chrono::days>(expires)};
                  const std::chrono::hh_mm_ss time{
                    expires - std::chrono::floor<std::chrono::days>(expires)};

                  list.emplace_back(std::format(
                    "   expires: {}/{}/{} - {:02}:{:02} (UTC)",
                    date.day(),
                    date.month(),
                    date.year(),
                    time.hours().count(),
                    time.minutes().count()));
                }

                {
                  const std::chrono::year_month_day date{std::chrono::floor<std::chrono::days>(
                    infraction.createdAt())};
                  const std::chrono::hh_mm_ss time{
                    infraction.createdAt() - std::chrono::floor<std::chrono::days>(infraction.createdAt())};

                  list.emplace_back(std::format(
                    "   created: {}/{}/{} - {:02}:{:02} (UTC)",
                    date.day(),
                    date.month(),
                    date.year(),
                    time.hours().count(),
                    time.minutes().count()));
                }
              });
          }
        });

      return list;
    }

    return {"Unknown sub literal"};
  };

  _commandManager.RegisterCommand("infraction", infractionHandler);
  _commandManager.RegisterCommand("i", infractionHandler);

  // incognito command
  _commandManager.RegisterCommand(
    "incognito",
    [this](
      const std::span<const std::string>&,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRecord = _serverInstance.GetDataDirector().GetCharacter(characterUid);
      if (not invokerRecord)
        return {"Server error"};

      bool isAdmin = false;
      invokerRecord.Immutable([&isAdmin](const data::Character& character)
        {
          isAdmin = character.role() != data::Character::Role::User;
        });

      if (not isAdmin)
        return {};

      bool wasIncognito = false;
      invokerRecord.Mutable([&wasIncognito](data::Character& character)
        {
          wasIncognito = character.role() == data::Character::Role::Op;

          if (wasIncognito)
          {
            character.role() = data::Character::Role::GameMaster;
          }
          else
          {
            character.role() = data::Character::Role::Op;
          }
        });

      if (wasIncognito)
      {
        return {"Incognito mode turned off"};
      }

      return {"Incognito mode turned on"};
    });

  // observer command
  _commandManager.RegisterCommand(
    "observer",
    [this](
      const std::span<const std::string>&,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRecord = _serverInstance.GetDataDirector().GetCharacter(characterUid);
      if (not invokerRecord)
        return {"Server error"};

      bool isStaff = false;
      invokerRecord.Immutable([&isStaff](const data::Character& character)
        {
          isStaff = character.role() != data::Character::Role::User;
        });

      if (not isStaff)
        return {};

      auto& roomSystem = _serverInstance.GetRoomSystem();

      // Other clients only learn who is an observer when the character enters the room.
      if (roomSystem.IsCharacterInRoom(characterUid))
        return {"Leave the room before changing observer mode"};

      const bool isObserver = not roomSystem.IsObserver(characterUid);
      if (not _serverInstance.GetRanchDirector().SendObserverState(characterUid, isObserver))
        return {"Go to a ranch before changing observer mode"};

      roomSystem.SetObserver(characterUid, isObserver);

      if (not isObserver)
        return {"Observer mode turned off"};

      return {
        "Observer mode turned on",
        "Enter a room to watch its races (not available in training)"};
    });

  // info command
  _commandManager.RegisterCommand(
    "info",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRank = GetStaffRank(characterUid);
      if (not invokerRank)
        return {};

      if (arguments.empty())
        return {"info",
          " [user/character] [name]"};

      const auto subject = arguments[0];

      const auto dumpCharacterInfo = [this](const data::Character& character)
      {
        const auto userInstance = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(
          character.uid());

        std::vector<std::string> response;
        response.emplace_back(std::format("'{}' ({}) is user '{}'", character.name(), character.uid(), userInstance.userName));

        if (character.guildUid() != data::InvalidUid)
        {
          const auto guildRecord = _serverInstance.GetDataDirector().GetGuild(
            character.guildUid());
          if (guildRecord)
          {
            guildRecord.Immutable([&response, characterUid = character.uid()](
                                    const data::Guild& guild)
              {
                if (guild.owner() == characterUid)
                {
                  response.emplace_back(std::format(
                    "Owner of a guild '{}' ({})",
                    guild.name(),
                    guild.uid()));
                }
                else if (std::ranges::contains(guild.officers(), characterUid))
                {
                  response.emplace_back(std::format(
                    "Officer of a guild '{}' ({})",
                    guild.name(),
                    guild.uid()));
                }
                else
                {
                  response.emplace_back(std::format(
                    "Member of a guild '{}' ({})",
                    guild.name(),
                    guild.uid()));
                }
              });
          }
          else
          {
            response.emplace_back(std::format("Member of unavailable guild {}", character.guildUid()));
          }
        }

        if (userInstance.roomUid > 0)
          response.emplace_back(std::format("Currently in a room {}", userInstance.roomUid));
        else
          response.emplace_back(std::format("Currently at a ranch"));

        response.emplace_back(std::format("Horses:"));

        const auto mountRecord = _serverInstance.GetDataDirector().GetHorse(character.mountUid());
        if (mountRecord)
        {
          mountRecord.Immutable([&response](const data::Horse& horse)
            {
              response.emplace_back(std::format(" > '{}' ({})", horse.name(), horse.uid()));
            });
        }
        else
        {
          response.emplace_back(" * mount not available");
        }

        const auto horseRecords = _serverInstance.GetDataDirector().GetHorseCache().Get(
          character.horses());

        if (horseRecords)
        {
          for (const auto& horseRecord : *horseRecords)
          {
            horseRecord.Immutable([&response](const data::Horse& horse)
              {
                response.emplace_back(std::format(" - {} ({})", horse.name(), horse.uid()));
              });
          }
        }
        else
        {
          response.emplace_back(" - horses not available");
        }

        response.emplace_back(std::format("Pets:"));
        const auto petRecords = _serverInstance.GetDataDirector().GetPetCache().Get(
          character.pets());
        if (petRecords)
        {
          for (const auto& petRecord : *petRecords)
          {
            petRecord.Immutable([&response](const data::Pet& pet)
              {
                response.emplace_back(std::format(" - {} ({})", pet.name(), pet.uid()));
              });
          }
        }
        else
        {
          response.emplace_back(" - pets not available");
        }

        return response;
      };

      if (subject == "character")
      {
        if (arguments.size() < 2)
        {
          return {"info character [name]"};
        }

        const auto name = arguments[1];
        for (const auto& [userName, userInstance] : _serverInstance.GetLobbyDirector().GetUsers())
        {
          const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
            userInstance.characterUid);
          if (not characterRecord)
            continue;

          std::string characterName;
          characterRecord.Immutable([&characterName](const data::Character& character)
            {
              characterName = character.name();
            });

          if (characterName != name)
            continue;

          std::vector<std::string> response;
          characterRecord.Immutable([&response, &dumpCharacterInfo](const data::Character& character)
            {
              response = dumpCharacterInfo(character);
            });

          return response;
        }

        return {std::format("Character '{}' is not online", name)};
      }
      else if (subject == "user")
      {
        if (arguments.size() < 2)
        {
          return {"info user [name]"};
        }

        const auto name = arguments[1];
        if (not _serverInstance.GetLobbyDirector().IsUserOnline(name))
        {
          return {std::format("User '{}' is not online", name)};
        }

        const auto& userInstance = _serverInstance.GetLobbyDirector().GetUser(name);
        const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
          userInstance.characterUid);

        if (not characterRecord)
        {
          return {std::format("User '{}' does not have a character", name)};
        }

        std::vector<std::string> response;
        characterRecord.Immutable([&response, &dumpCharacterInfo](
                                    const data::Character& character)
          {
            response = dumpCharacterInfo(character);
          });

        return response;
      }

      return {"Unknown sub-literal"};
    });

  // mod command
  _commandManager.RegisterCommand(
    "mod",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRank = GetStaffRank(characterUid);
      if (not invokerRank)
        return {};

      const auto invokerRecord = _serverInstance.GetDataDirector().GetCharacter(characterUid);
      if (not invokerRecord)
        return {"Server error"};

      std::string invokerCharacterName{};
      invokerRecord.Immutable([&invokerCharacterName](const data::Character& character)
      {
        invokerCharacterName = character.name();
      });
      const auto invokerUserName = _serverInstance.GetLobbyDirector().GetUserByCharacterUid(characterUid).userName;

      if (arguments.empty())
        return {"mod",
          " reset user [name]",
          " rename [horse/pet/guild/room] [uid] [name]",
          " transfer guild [guildUid] [newOwnerUsername]",
          " give carrots [amount] [name]"};

      const auto& subcommand = arguments[0];
      if (subcommand == "reset")
      {
        if (arguments.size() < 2)
          return {"mod reset",
            "  user [name]"};

        const auto& subject = arguments[1];
        if (subject == "user")
        {
          if (arguments.size() < 3)
          {
            return {"mod reset user",
              "   [name]"};
          }

          // Get user record from user name
          std::string username = arguments[2];
          const auto& userRecord = _serverInstance.GetDataDirector().GetUser(username);
          if (not userRecord.IsAvailable())
            return {
              std::format("User '{}' does not exist or is currently unavailable", username)};

          // Character UID before the reset
          data::Uid targetCharacterUid{data::InvalidUid};
          userRecord.Mutable([&targetCharacterUid](data::User& user)
            {
              targetCharacterUid = user.characterUid();
              user.characterUid() = data::InvalidUid;
            });

          if (targetCharacterUid == data::InvalidUid)
            return {
              std::format("User '{}' does not have a character", username)};

          // TODO: Persist changes to the user record
          // Commented out due to assert throwing on login when getting user record
          // _serverInstance.GetDataDirector().GetUserCache().Save(username);

          // Disconnect from all directors
          _serverInstance.GetRaceDirector().DisconnectCharacter(targetCharacterUid);
          _serverInstance.GetRanchDirector().Disconnect(targetCharacterUid);
          _serverInstance.GetLobbyDirector().DisconnectCharacter(targetCharacterUid);

          spdlog::info("GM {} ({}) has reset user '{}' whose character uid was '{}'",
            invokerUserName,
            invokerCharacterName,
            username,
            targetCharacterUid);

          return {
            std::format("User '{}' with character uid {} has been reset",
              username,
              targetCharacterUid)};
        }
      }
      else if (subcommand == "rename")
      {
        if (arguments.size() < 2)
          return {
            "mod rename",
            "  [horse/pet/guild/room] [uid] [name]",
            "  [macro] [username]"};

        const auto& concatString = [](
                                     const std::span<const std::string>& arguments,
                                     std::string separator = " ") -> const std::string
        {
          std::string str{};
          for (size_t i = 0; i < arguments.size(); ++i)
          {
            str += arguments[i];
            if (i + 1 < arguments.size())
              str += separator;
          }
          return str;
        };

        const auto& option = arguments[1];
        if (option == "horse")
        {
          if (arguments.size() < 3)
            return {
              "mod rename horse",
              "   [uid] [name]"};

          const auto& horseUid = std::atoi(arguments[2].c_str());
          if (horseUid == data::InvalidUid)
            return {"Invalid horse UID"};

          const auto& horseRecord = _serverInstance.GetDataDirector().GetHorse(horseUid);
          if (not horseRecord.IsAvailable())
            return {
              std::format("Horse '{}' does not exist or is currently unavailable", horseUid)};

          if (arguments.size() < 4)
            return {
              std::format("mod rename horse {}", horseUid),
              "    [name]"};

          std::string previousName{};
          // Join remaining arguments to form new name
          std::string newName = concatString(arguments.subspan(3));
          horseRecord.Mutable([&previousName, newName](data::Horse& horse)
            {
              previousName = horse.name();
              horse.name() = newName;
            });

          spdlog::info("GM {} ({}) has renamed horse '{}' from '{}' to '{}'",
            invokerUserName,
            invokerCharacterName,
            horseUid,
            previousName,
            newName);

          return {
            std::format("Horse '{}' has been renamed from '{}' to '{}'",
              horseUid,
              previousName,
              newName)};
        }
        else if (option == "pet")
        {
          if (arguments.size() < 3)
            return {
              "mod rename pet",
              "   [uid] [name]"};

          const auto& petUid = std::atoi(arguments[2].c_str());
          if (petUid == data::InvalidUid)
            return {"Invalid pet UID"};

          const auto& petRecord = _serverInstance.GetDataDirector().GetPet(petUid);
          if (not petRecord.IsAvailable())
            return {
              std::format("Pet '{}' does not exist or is currently unavailable", petUid)};

          if (arguments.size() < 4)
            return {
              std::format("mod rename pet {}", petUid),
              "    [name]"};

          std::string previousName{};
          // Join remaining arguments to form new name
          std::string newName = concatString(arguments.subspan(3));
          petRecord.Mutable([&previousName, newName](data::Pet& pet)
            {
              previousName = pet.name();
              pet.name() = newName;
            });

          spdlog::info("GM {} ({}) has renamed pet '{}' from '{}' to '{}'",
            invokerUserName,
            invokerCharacterName,
            petUid,
            previousName,
            newName);

          return {
            std::format("Pet '{}' has been renamed from '{}' to '{}'",
              petUid,
              previousName,
              newName)};
        }
        else if (option == "guild")
        {
          if (arguments.size() < 3)
            return {
              "mod rename guild",
              "   [uid] [name]"};

          const auto& guildUid = std::atoi(arguments[2].c_str());
          if (guildUid == data::InvalidUid)
            return {"Invalid guild UID"};

          const auto& guildRecord = _serverInstance.GetDataDirector().GetGuild(guildUid);
          if (not guildRecord.IsAvailable())
            return {
              std::format("Guild '{}' does not exist or is currently unavailable", guildUid)};

          if (arguments.size() < 4)
            return {
              std::format("mod rename guild {}", guildUid),
              "    [name]"};

          std::string previousName{};
          // Join remaining arguments to form new name
          std::string newName = concatString(arguments.subspan(3));

          // The name is assigned only by the claim, which fails if another guild holds the name.
          const bool isNameClaimed = _serverInstance.GetDataDirector().GetDataSource().ClaimGuildName(
            guildUid,
            newName);
          if (not isNameClaimed)
            return {
              std::format("Guild name '{}' is already taken", newName)};

          guildRecord.Mutable([&previousName, newName](data::Guild& guild)
            {
              previousName = guild.name();
              guild.name() = newName;
            });

          spdlog::info("GM {} ({}) has renamed guild '{}' from '{}' to '{}'",
            invokerUserName,
            invokerCharacterName,
            guildUid,
            previousName,
            newName);

          return {
            std::format("Guild '{}' has been renamed from '{}' to '{}'",
              guildUid,
              previousName,
              newName)};
        }
        else if (option == "room")
        {
          if (arguments.size() < 3)
            return {
              "mod rename room",
              "   [uid] [name]"};

          const auto& roomUid = std::atoi(arguments[2].c_str());
          if (roomUid == data::InvalidUid)
            return {"Invalid room UID"};

          bool roomExists = _serverInstance.GetRoomSystem().RoomExists(roomUid);
          if (not roomExists)
            return {
              std::format("Room '{}' does not exist", roomUid)};

          if (arguments.size() < 4)
            return {
              std::format("mod rename room {}", roomUid),
              "    [name]"};

          std::string previousName{};
          std::string newName = concatString(arguments.subspan(3));
          _serverInstance.GetRoomSystem().GetRoom(
            roomUid,
            [&previousName, newName](Room& room)
            {
              previousName = room.GetRoomDetails().name;
              room.GetRoomDetails().name = newName;
            });

          _serverInstance.GetRaceDirector().NotifyRoomNameChanged(roomUid);

          spdlog::info("GM {} ({}) has renamed room '{}' from '{}' to '{}'",
            invokerUserName,
            invokerCharacterName,
            roomUid,
            previousName,
            newName);

          return {
            std::format("Room '{}' has been renamed from '{}' to '{}'",
              roomUid,
              previousName,
              newName)};
        }
        else if (option == "macro")
        {
          // mod rename macro [username]
          if (arguments.size() < 3)
            return {
              "mod rename macro",
              "   [username]"};

          const std::string& targetUserName = arguments[2];

          const auto userRecord = _serverInstance.GetDataDirector().GetUser(targetUserName);
          if (not userRecord.IsAvailable())
            return {std::format("User '{}' does not exist or is currently unavailable", targetUserName)};

          data::Uid targetCharacterUid{data::InvalidUid};
          userRecord.Immutable([&targetCharacterUid](const data::User& user)
            {
              targetCharacterUid = user.characterUid();
            });

          if (targetCharacterUid == data::InvalidUid)
            return {std::format("User '{}' does not have a character", targetUserName)};

          const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(targetCharacterUid);
          if (not characterRecord)
            return {std::format("Character for user '{}' is unavailable", targetUserName)};

          data::Uid settingsUid{data::InvalidUid};
          characterRecord.Immutable([&settingsUid](const data::Character& character)
            {
              settingsUid = character.settingsUid();
            });

          if (settingsUid == data::InvalidUid)
            return {std::format("User '{}' does not have a settings record", targetUserName)};

          const auto settingsRecord = _serverInstance.GetDataDirector().GetSettings(settingsUid);
          if (not settingsRecord)
            return {std::format("Settings record for user '{}' is unavailable", targetUserName)};

          settingsRecord.Mutable(
            [](data::Settings& settings)
            {
              settings.macros() = std::array<std::string, 8>{};
            });

          spdlog::info("GM {} ({}) cleared all macros for user '{}'",
            invokerUserName,
            invokerCharacterName,
            targetUserName);

          return {std::format("All macros cleared for user '{}'", targetUserName)};
        }
      }
      else if (subcommand == "transfer")
      {
        if (arguments.size() < 2)
          return {
            "mod transfer",
            "  guild [guildUid] [newOwnerUsername]"};

        const auto& subject = arguments[1];
        if (subject == "guild")
        {
          if (arguments.size() < 3)
            return {
              "mod transfer guild",
              "   [guildUid] [newOwnerUsername]"};

          const auto guildUid = std::atoi(arguments[2].c_str());
          if (guildUid == data::InvalidUid)
            return {"Invalid guild UID"};

          const auto& guildRecord = _serverInstance.GetDataDirector().GetGuild(guildUid);
          if (not guildRecord.IsAvailable())
            return {
              std::format("Guild '{}' does not exist or is currently unavailable", guildUid)};

          if (arguments.size() < 4)
            return {
              std::format("mod transfer guild {}", guildUid),
              "    [newOwnerUsername]"};

          const std::string& newOwnerUserName = arguments[3];
          const auto newOwnerUserRecord = _serverInstance.GetDataDirector().GetUser(newOwnerUserName);
          if (not newOwnerUserRecord.IsAvailable())
            return {std::format("User '{}' does not exist or is currently unavailable", newOwnerUserName)};

          data::Uid newOwnerCharacterUid{data::InvalidUid};
          newOwnerUserRecord.Immutable([&newOwnerCharacterUid](const data::User& user)
            {
              newOwnerCharacterUid = user.characterUid();
            });

          if (newOwnerCharacterUid == data::InvalidUid)
            return {std::format("User '{}' does not have a character", newOwnerUserName)};

          bool isMember = false;
          guildRecord.Immutable([&isMember, newOwnerCharacterUid](const data::Guild& guild)
            {
              const auto& members = guild.members();
              isMember = std::find(members.begin(), members.end(), newOwnerCharacterUid) != members.end();
            });

          if (not isMember)
            return {std::format("User '{}' is not a member of guild '{}'", newOwnerUserName, guildUid)};

          std::string guildName{};
          data::Uid previousOwnerUid{data::InvalidUid};
          guildRecord.Mutable([&guildName, &previousOwnerUid, newOwnerCharacterUid](data::Guild& guild)
            {
              guildName = guild.name();
              previousOwnerUid = guild.owner();
              guild.owner() = newOwnerCharacterUid;
              // Remove new owner from officers if they were one, and ensure
              // old owner is not lingering in the officers list.
              auto& officers = guild.officers();
              std::erase(officers, newOwnerCharacterUid);
              std::erase(officers, previousOwnerUid);
            });

          spdlog::info("GM {} ({}) transferred ownership of guild '{}' ({}) from uid {} to {} ({})",
            invokerUserName,
            invokerCharacterName,
            guildName,
            guildUid,
            previousOwnerUid,
            newOwnerCharacterUid,
            newOwnerUserName);

          return {
            std::format("Guild '{}' ownership transferred to '{}'", guildName, newOwnerUserName)};
        }
      }
      else if (subcommand == "give")
      {
        if (*invokerRank < data::Character::StaffRank::Admin)
          return {"Only Admin-rank staff can give carrots to users."};

        const std::vector<std::string> giveHelp = {
            "mod give",
            "  carrots [amount] [name]"};

        if (arguments.size() < 2)
          return giveHelp;

        const auto& subCommandOption = arguments[1];
        if (subCommandOption == "carrots")
        {
          if (arguments.size() < 3)
            return {
              std::format("mod give carrots"),
              "   [amount] [name]"};

          int32_t carrotAmount{};
          try
          {
            const int64_t amount = std::stoll(arguments[2].c_str());
            if (amount > std::numeric_limits<int32_t>::max())
              carrotAmount = std::numeric_limits<int32_t>::max();
            else if (amount < std::numeric_limits<int32_t>::min())
              carrotAmount = std::numeric_limits<int32_t>::min();
            else
              carrotAmount = static_cast<int32_t>(amount);
          }
          catch (const std::invalid_argument&)
          {
            return {"The amount entered was not valid."};
          }
          catch (const std::out_of_range&)
          {
            return {"The amount entered was out of range."};
          }
          catch (const std::exception& ex)
          {
            return {
              "There was an error parsing carrot amount.\n",
              std::format("{}", ex.what())};
          }

          if (arguments.size() < 4)
            return {
              std::format("mod give carrots {}", carrotAmount),
              "    [name]"};

          const std::string& targetUserName = arguments[3];
          const auto targetUserRecord = _serverInstance.GetDataDirector().GetUser(targetUserName);
          if (not targetUserRecord.IsAvailable())
            return {std::format("User '{}' does not exist or is currently unavailable", targetUserName)};

          data::Uid targetCharacterUid{data::InvalidUid};
          targetUserRecord.Immutable(
            [&targetCharacterUid](const data::User& user)
            {
              targetCharacterUid = user.characterUid();
            });

          if (targetCharacterUid == data::InvalidUid)
            return {std::format("User '{}' does not have a character", targetUserName)};

          const auto targetCharacterRecord = _serverInstance.GetDataDirector().GetCharacter(targetCharacterUid);
          if (not targetCharacterRecord.IsAvailable())
            return {std::format("Character '{}' does not exist or is currently unavailable", targetCharacterUid)};

          int32_t previousBalance{};
          int32_t newBalance{};
          std::string targetCharacterName{};
          targetCharacterRecord.Mutable(
            [&targetCharacterName, &previousBalance, &newBalance, carrotAmount](data::Character& character)
            {
              targetCharacterName = character.name();
              previousBalance = character.carrots();

              const int64_t temporaryCarrotBalance = static_cast<int64_t>(character.carrots());
              if (temporaryCarrotBalance + carrotAmount > std::numeric_limits<int32_t>::max())
                character.carrots() = std::numeric_limits<int32_t>::max();
              else if (temporaryCarrotBalance + carrotAmount < std::numeric_limits<int32_t>::min())
                character.carrots() = std::numeric_limits<int32_t>::min();
              else
                character.carrots() = character.carrots() + carrotAmount;

              newBalance = character.carrots();
            });

          if (newBalance == previousBalance)
            return {
              std::format(
                "No changes were made to the character {} ('{}') balance.",
                targetCharacterUid,
                targetCharacterName)};

          spdlog::info("GM {} ({}) gave {} carrots to character {} ('{}') (previous balance {}, new balance {})",
            invokerUserName,
            invokerCharacterName,
            carrotAmount,
            targetCharacterUid,
            targetCharacterName,
            previousBalance,
            newBalance);

          return {
            std::format(
              "Character {} ('{}') was {} {} carrots (previous balance {}, new balance {})",
              targetCharacterUid,
              targetCharacterName,
              newBalance > previousBalance
                ? "credited"
                : "debited",
              std::abs(newBalance - previousBalance),
              previousBalance,
              newBalance)};
        }
        else
        {
          return giveHelp;
        }
      }

      return {"Unknown sub-command"};
    });

  // visit command
  _commandManager.RegisterCommand(
    "visit",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      // todo: temporary command while messenger is not available

      if (arguments.size() < 1)
        return {"Invalid command argument. (//visit <name>)"};

      // The name of the character the client wants to visit.
      const std::string visitingCharacterName = arguments[0];

      auto visitingCharacterUid = data::InvalidUid;
      bool visitingRanchLocked = true;

      const auto onlineCharacters = _serverInstance.GetRanchDirector().GetOnlineCharacters();

      for (const data::Uid onlineCharacterUid : onlineCharacters)
      {
        const auto onlineCharacterRecord = _serverInstance.GetDataDirector().GetCharacterCache().Get(
          onlineCharacterUid, false);

        if (not onlineCharacterRecord)
          continue;

        onlineCharacterRecord->Immutable(
          [&visitingCharacterUid, &visitingCharacterName, &visitingRanchLocked](
            const data::Character& character)
          {
            if (visitingCharacterName != character.name())
              return;

            visitingCharacterUid = character.uid();
            visitingRanchLocked = character.isRanchLocked();
          });

        if (visitingCharacterUid != data::InvalidUid)
          break;
      }

      if (visitingCharacterUid != data::InvalidUid)
      {
        if (visitingRanchLocked)
          return {
            std::format(
              "This player's ranch is locked.",
              visitingCharacterName)};

        _serverInstance.GetLobbyDirector().SetCharacterVisitPreference(
          characterUid, visitingCharacterUid);

        return {
          std::format(
            "Next time you enter the portal, you'll visit {}",
            visitingCharacterName)};
      }

      return {
        std::format("Nobody with the name '{}' is online.", visitingCharacterName),
        "Use //online to view online players."};
    });

  // town command
  _commandManager.RegisterCommand(
    "town",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      std::optional<uint32_t> channel;
      if (not arguments.empty())
      {
        const auto& argument = arguments[0];
        uint32_t value{};
        const auto [end, error] = std::from_chars(
          argument.data(), argument.data() + argument.size(), value);

        if (error != std::errc{}
          || end != argument.data() + argument.size()
          || value < 1
          || value > town::ChannelCount)
        {
          return {std::format(
            "Invalid town channel. (//town [1-{}])", town::ChannelCount)};
        }

        channel = value;
      }

      auto& ranchDirector = _serverInstance.GetRanchDirector();

      const auto visitedRancherUid = ranchDirector.GetVisitedRancherUid(characterUid);
      if (visitedRancherUid == data::InvalidUid)
        return {"You can only go to the town from a ranch."};

      const bool isInTown = town::IsTown(visitedRancherUid);
      if (isInTown && (not channel || town::GetChannelUid(*channel) == visitedRancherUid))
        return {std::format("You are already in {}.", town::GetName(visitedRancherUid))};

      const auto townUid = ranchDirector.FindTownChannel(channel);
      if (not townUid)
      {
        return {channel
          ? std::format("Town {} is full.", *channel)
          : std::string("All town channels are full.")};
      }

      // A forced summon makes the client move to the ranch right away.
      ranchDirector.SummonCharacter(
        characterUid, true, town::GetName(*townUid), 0, *townUid);

      return {std::format("Taking you to {}.", town::GetName(*townUid))};
    });

  // set command
  _commandManager.RegisterCommand(
    "set",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid invokerCharacterUid) -> std::vector<std::string>
    {
      // Overwriting progression values is Admin-only.
      const auto invokerRank = GetStaffRank(invokerCharacterUid);
      if (not invokerRank)
        return {};

      if (*invokerRank < data::Character::StaffRank::Admin)
        return {"Only Admin-rank staff can use this command."};

      if (arguments.size() < 2)
        return {"set",
          "  exp [value] [optional: user name]",
          "  carrots [value] [optional: user name]",
          "Values are overwritten, not added.",
          "Without a user name your own character is set."};

      const std::string& subLiteral = arguments[0];

      // Resolve the target character. Without a user name the invoker is targeted.
      auto targetCharacterUid = invokerCharacterUid;
      std::string targetUserName;

      if (arguments.size() > 2)
      {
        targetUserName = arguments[2];

        const auto userRecord = _serverInstance.GetDataDirector().GetUser(targetUserName);
        if (not userRecord.IsAvailable())
          return {
            std::format("User '{}' does not exist or is currently unavailable", targetUserName)};

        targetCharacterUid = data::InvalidUid;
        userRecord.Immutable([&targetCharacterUid](const data::User& user)
        {
          targetCharacterUid = user.characterUid();
        });

        if (targetCharacterUid == data::InvalidUid)
          return {std::format("User '{}' does not have a character", targetUserName)};
      }

      const auto characterRecord = _serverInstance.GetDataDirector().GetCharacter(
        targetCharacterUid);
      if (not characterRecord)
        return {"Character unavailable", "Try again later."};

      // Parse the value strictly, a typo must not silently set the value to zero.
      const std::string& valueArgument = arguments[1];
      int64_t value{};
      {
        const char* const begin = valueArgument.data();
        const char* const end = begin + valueArgument.size();

        const auto [parseEnd, errorCode] = std::from_chars(begin, end, value);
        if (errorCode != std::errc{} || parseEnd != end)
          return {std::format("'{}' is not a valid number", valueArgument)};
      }

      const auto invokerUserName =
        _serverInstance.GetLobbyDirector().GetUserByCharacterUid(invokerCharacterUid).userName;

      // Describes the character that was modified, for the response and the audit log.
      std::string characterName;

      if (subLiteral == "exp" || subLiteral == "experience")
      {
        constexpr int64_t MaxExperience = std::numeric_limits<uint32_t>::max();
        if (value < 0 || value > MaxExperience)
          return {std::format("Experience must be between 0 and {}", MaxExperience)};

        const auto experience = static_cast<uint32_t>(value);
        // The level always follows from the experience.
        const uint32_t level = _serverInstance.GetCharacterRegistry().GetLevelForExp(experience);

        uint32_t previousExperience{};
        uint32_t previousLevel{};
        characterRecord.Mutable(
          [&characterName, &previousExperience, &previousLevel, experience, level](
            data::Character& character)
          {
            previousExperience = character.experience();
            previousLevel = character.level();

            character.experience() = experience;
            character.level() = level;

            characterName = character.name();
          });

        spdlog::info("Admin {} set experience of '{}' ({}) from {} to {} (level {} to {})",
          invokerUserName,
          characterName,
          targetCharacterUid,
          previousExperience,
          experience,
          previousLevel,
          level);

        return {
          std::format("Experience of '{}' set to {} (was {})",
            characterName,
            experience,
            previousExperience),
          std::format("Level is now {} (was {})", level, previousLevel),
          "Restart the game for the changes to apply."};
      }

      if (subLiteral == "carrots")
      {
        constexpr int64_t MaxCarrots = std::numeric_limits<int32_t>::max();
        if (value < 0 || value > MaxCarrots)
          return {std::format("Carrots must be between 0 and {}", MaxCarrots)};

        const auto carrots = static_cast<int32_t>(value);

        int32_t previousCarrots{};
        characterRecord.Mutable(
          [&characterName, &previousCarrots, carrots](data::Character& character)
          {
            previousCarrots = character.carrots();
            character.carrots() = carrots;

            characterName = character.name();
          });

        spdlog::info("Admin {} set carrots of '{}' ({}) from {} to {}",
          invokerUserName,
          characterName,
          targetCharacterUid,
          previousCarrots,
          carrots);

        return {
          std::format("Carrots of '{}' set to {} (was {})",
            characterName,
            carrots,
            previousCarrots),
          "Restart the game for the changes to apply."};
      }

      return {"Unknown sub-literal"};
    });

  // reload command
  _commandManager.RegisterCommand(
    "reload",
    [this](
      const std::span<const std::string>& arguments,
      data::Uid characterUid) -> std::vector<std::string>
    {
      const auto invokerRank = GetStaffRank(characterUid);
      if (not invokerRank || *invokerRank != data::Character::StaffRank::Admin)
        return {};

      if (arguments.empty())
      {
        return {
          "reload",
          "  config",
          "  character [username]"};
      }

      if (arguments[0] == "config")
      {
        try
        {
          _serverInstance.LoadConfigurations();
        }
        catch (const std::exception& x)
        {
          spdlog::error("Failed to load configurations: {}", x.what());
          return {
            "Error trying to load game"
            "and server configs."
            "See the server console."};
        }

        return {
          "Game and server configs",
          "were reloaded"};
      }

      if (arguments[0] == "character")
      {
        if (arguments.size() < 2)
          return {"reload character [username]"};

        const std::string& targetUserName = arguments[1];
        try
        {
          _serverInstance.GetDataDirector().ExpireCharacterData(targetUserName);
        }
        catch (const std::exception& x)
        {
          spdlog::error(
            "Failed to reload character for user '{}' from data source: {}",
            targetUserName,
            x.what());
          return {std::format("Failed to reload character: {}", x.what())};
        }

        return {std::format("Character for user '{}' reloaded", targetUserName)};
      }

      return {
        "reload",
        "  config",
        "  character [username]"};
    });
}

} // namespace server
