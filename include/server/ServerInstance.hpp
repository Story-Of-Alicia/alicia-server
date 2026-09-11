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

#ifndef INSTANCE_HPP
#define INSTANCE_HPP

#include "authentication/AuthenticationService.hpp"
#include "server/chat/AllChatDirector.hpp"
#include "server/chat/PrivateChatDirector.hpp"
#include "server/Config.hpp"
#include "server/event/GameEvent.hpp"
#include "server/lobby/LobbyDirector.hpp"
#include "server/messenger/MessengerDirector.hpp"
#include "server/race/RaceDirector.hpp"
#include "server/ranch/BreedingMarket.hpp"
#include "server/ranch/Genetics.hpp"
#include "server/ranch/RanchDirector.hpp"
#include "server/system/ChatSystem.hpp"
#include "server/system/GameEventSystem.hpp"
#include "server/system/HorseSystem.hpp"
#include "server/system/InfractionSystem.hpp"
#include "server/system/ItemSystem.hpp"
#include "server/system/MatchmakingSystem.hpp"
#include "server/system/ModerationSystem.hpp"
#include "server/system/OtpSystem.hpp"
#include "server/system/QuestSystem.hpp"
#include "server/system/RanchManagementSystem.hpp"
#include "server/system/RewardSystem.hpp"
#include "server/system/RoomSystem.hpp"
#include "server/telemetry/Telemetry.hpp"

#include <libserver/data/DataDirector.hpp>
#include <libserver/registry/AchievementRegistry.hpp>
#include <libserver/registry/AiRiderRegistry.hpp>
#include <libserver/registry/BreedingRegistry.hpp>
#include <libserver/registry/CharacterRegistry.hpp>
#include <libserver/registry/CourseRegistry.hpp>
#include <libserver/registry/HorseRegistry.hpp>
#include <libserver/registry/HousingRegistry.hpp>
#include <libserver/registry/ItemRegistry.hpp>
#include <libserver/registry/MagicRegistry.hpp>
#include <libserver/registry/MissionRegistry.hpp>
#include <libserver/registry/PetRegistry.hpp>
#include <libserver/registry/QuestItemRegistry.hpp>
#include <libserver/registry/QuestRegistry.hpp>
#include <libserver/registry/SpeedRegistry.hpp>
#include <libserver/registry/SystemContentRegistry.hpp>
#include <libserver/registry/WeatherRegistry.hpp>

#include <spdlog/spdlog.h>

namespace server
{

class ServerInstance final
{
public:
  //! Constructor.
  //! @param resourceDirectory Directory for server resources.
  explicit ServerInstance(const std::filesystem::path& resourceDirectory);
  ~ServerInstance();

  //! Initializes the server instance.
  void Initialize();
  //! Terminates the server instance.
  void Terminate();

  //! Loads configurations.
  void LoadConfigurations();

  //! Returns reference to the authentication service.
  //! @returns Reference to the authentication service.
  AuthenticationService& GetAuthenticationService();

  //! Returns reference to the data director.
  //! @returns Reference to the data director.
  DataDirector& GetDataDirector();

  //! Returns reference to the lobby director.
  //! @returns Reference to the lobby director.
  LobbyDirector& GetLobbyDirector();

  //! Returns reference to the ranch director.
  //! @returns Reference to the ranch director.
  RanchDirector& GetRanchDirector();

  //! Returns reference to the race director.
  //! @returns Reference to the race director.
  RaceDirector& GetRaceDirector();

  //! Returns reference to the messenger director.
  //! @returns Reference to the messenger director.
  MessengerDirector& GetMessengerDirector();

  //! Returns reference to the all chat director.
  //! @returns Reference to the all chat director.
  AllChatDirector& GetAllChatDirector();

  //! Returns reference to the private chat director.
  //! @returns Reference to the private chat director.
  PrivateChatDirector& GetPrivateChatDirector();

  //! Returns reference to the Achievement registry.
  //! @returns Reference to the Achievement registry.
  registry::AchievementRegistry& GetAchievementRegistry();

  //! Returns reference to the Character registry.
  //! @returns Reference to the Character registry.
  registry::CharacterRegistry& GetCharacterRegistry();

  //! Returns reference to the Course registry.
  //! @returns Reference to the Course registry.
  registry::CourseRegistry& GetCourseRegistry();

  //! Returns reference to the Horse registry.
  //! @returns Reference to the Horse registry.
  registry::HorseRegistry& GetHorseRegistry();

  //! Returns reference to the Housing registry.
  //! @returns Reference to the Housing registry.
  registry::HousingRegistry& GetHousingRegistry();

  //! Returns reference to the Item registry.
  //! @returns Reference to the Item registry.
  registry::ItemRegistry& GetItemRegistry();

  //! Returns reference to the Pet registry.
  //! @returns Reference to the Pet registry.
  registry::PetRegistry& GetPetRegistry();

  //! Returns reference to the Quest registry.
  //! @returns Reference to the Quest registry.
  registry::QuestRegistry& GetQuestRegistry();

  //! Returns reference to the Mission registry.
  //! @returns Reference to the Mission registry.
  registry::MissionRegistry& GetMissionRegistry();

  //! Returns reference to the Quest item registry.
  //! @returns Reference to the Quest item registry.
  registry::QuestItemRegistry& GetQuestItemRegistry();

  //! Returns reference to the Magic registry.
  //! @returns Reference to the Magic registry.
  registry::MagicRegistry& GetMagicRegistry();

  //! Returns reference to the AI rider registry.
  //! @returns Reference to the AI rider registry.
  registry::AiRiderRegistry& GetAiRiderRegistry();

  //! Returns reference to the system content registry.
  //! @returns Reference to the system content registry.
  registry::SystemContentRegistry& GetSystemContentRegistry();

  //! Returns reference to the weather registry.
  //! @returns Reference to the weather registry.
  registry::WeatherRegistry& GetWeatherRegistry();

  //! Returns reference to the breeding registry.
  //! @returns Reference to the breeding registry.
  registry::BreedingRegistry& GetBreedingRegistry();

  //! Returns reference to the speed registry.
  //! @returns Reference to the speed registry.
  registry::SpeedRegistry& GetSpeedRegistry();

  //! Returns reference to the game event bus.
  //! @returns Reference to the game event bus.
  GameEventBus& GetGameEventBus();

  //! Returns reference to the game event system.
  //! @returns Reference to the game event system.
  GameEventSystem& GetGameEventSystem();

  //! Returns reference to the chat system.
  //! @returns Reference to the chat system.
  ChatSystem& GetChatSystem();

  //! Returns reference to the infraction system.
  //! @returns Reference to the infraction system.
  InfractionSystem& GetInfractionSystem();

  //! Returns reference to the item system.
  //! @returns Reference to the item system.
  ItemSystem& GetItemSystem();

  //! Returns reference to the horse system.
  //! @returns Reference to the horse system.
  HorseSystem& GetHorseSystem();

  //! Returns reference to the moderation system.
  //! @return Reference to the moderation system.
  ModerationSystem& GetModerationSystem();

  //! Returns reference to the OTP system.
  //! @returns Reference to the OTP system.
  OtpSystem& GetOtpSystem();

  //! Returns reference to the room system.
  //! @returns Reference to the room system.
  RoomSystem& GetRoomSystem();

  //! Returns reference to the quest system.
  //! @returns Reference to the quest system.
  QuestSystem& GetQuestSystem();

  //! Returns reference to the ranch management system.
  RanchManagementSystem& GetRanchManagementSystem();

  //! Returns reference to the matchmaking system.
  //! @returns Reference to the matchmaking system.
  MatchmakingSystem& GetMatchmakingSystem();

  //! Returns reference to the reward system.
  //! @returns Reference to the reward system.
  RewardSystem& GetRewardSystem();

  //! Returns reference to the telemetry.
  //! @returns Reference to the telemetry.
  Telemetry& GetTelemetry();

  //! Returns reference to the genetics system.
  //! @returns Reference to the genetics system.
  Genetics& GetGenetics();

  //! Returns reference to the breeding market.
  //! @returns Reference to the breeding market.
  BreedingMarket& GetBreedingMarket();

  //! Returns reference to the settings.
  //! @returns Reference to the settings.
  Config& GetSettings();

private:

  template<typename T>
  void RunDirectorTaskLoop(T& director)
  {
    using Clock = std::chrono::steady_clock;

    constexpr uint64_t TicksPerSecond = 50;
    constexpr uint64_t millisPerTick = 1000ull / TicksPerSecond;

    Clock::time_point lastTick;
    while (_shouldRun.load(std::memory_order::relaxed))
    {
      const auto timeNow = Clock::now();
      // Time delta between ticks [ms].
      const auto tickDelta = std::chrono::duration_cast<
        std::chrono::milliseconds>(timeNow - lastTick);

      if (tickDelta < std::chrono::milliseconds(millisPerTick))
      {
        const auto sleepMs = millisPerTick - tickDelta.count();
        std::this_thread::sleep_for(
          std::chrono::milliseconds(sleepMs));
        continue;
      }

      lastTick = timeNow;

      try
      {
        director.Tick();
      }
      catch (const std::exception& x)
      {
        spdlog::error("Exception in tick loop: {}", x.what());
      }
    }
  }

  //! Atomic flag indicating whether the server should run.
  std::atomic_bool _shouldRun{false};

  //! A path to the resource directory.
  std::filesystem::path _resourceDirectory;
  //! A config.
  Config _config;

  //! A thread of the authentication service.
  std::thread _authenticationThread;
  //! An authentication service.
  AuthenticationService _authenticationService;

  //! A thread of the data director.
  std::thread _dataDirectorThread;
  //! A data director.
  DataDirector _dataDirector;

  //! A thread of the lobby director.
  std::thread _lobbyDirectorThread;
  //! A lobby director.
  LobbyDirector _lobbyDirector;

  //! A thread for the messenger director.
  std::thread _messengerThread;
  //! A messenger director.
  MessengerDirector _messengerDirector;

  //! A thread for the all chat director.
  std::thread _allChatDirectorThread;
  //! An all chat director.
  AllChatDirector _allChatDirector;

  //! A thread for the private chat director.
  std::thread _privateChatDirectorThread;
  //! A private chat director.
  PrivateChatDirector _privateChatDirector;

  //! A thread of the ranch director.
  std::thread _ranchDirectorThread;
  //! A ranch director.
  RanchDirector _ranchDirector;

  //! A thread of the race director.
  std::thread _raceDirectorThread;
  //! A race director.
  RaceDirector _raceDirector;

  //! A registry of achievements.
  registry::AchievementRegistry _achievementRegistry;
  //! A registry of character level info.
  registry::CharacterRegistry _characterRegistry;
  //! A registry of courses.
  registry::CourseRegistry _courseRegistry;
  //! A registry of horses.
  registry::HorseRegistry _horseRegistry;
  //! A registry of housing.
  registry::HousingRegistry _housingRegistry;
  //! A registry of items.
  registry::ItemRegistry _itemRegistry;
  //! A registry of magic slots.
  registry::MagicRegistry _magicRegistry;
  //! A registry of pets.
  registry::PetRegistry _petRegistry;
  //! A registry of quests.
  registry::QuestRegistry _questRegistry;
  //! A registry of missions.
  registry::MissionRegistry _missionRegistry;
  //! A registry of AI riders.
  registry::AiRiderRegistry _aiRiderRegistry;
  //! A registry of quest item spawn decks.
  registry::QuestItemRegistry _questItemRegistry;
  //! The system content registry.
  registry::SystemContentRegistry _systemContentRegistry;
  //! A registry of breeding config data.
  registry::BreedingRegistry _breedingRegistry;
  //! A registry of speed config data.
  registry::SpeedRegistry _speedRegistry;
  //! A registry of weather config data.
  registry::WeatherRegistry _weatherRegistry;

  //! The game event bus.
  GameEventBus _gameEventBus;

  //! A chat system.
  ChatSystem _chatSystem;
  //! The game event system.
  GameEventSystem _gameEventSystem;
  //! An infraction system.
  InfractionSystem _infractionSystem;
  //! An item system.
  ItemSystem _itemSystem;
  //! A horse system.
  HorseSystem _horseSystem;
  //! An OTP system.
  OtpSystem _otpSystem;
  //! A moderation system
  ModerationSystem _moderationSystem;
  //! A quest system.
  QuestSystem _questSystem;
  //! A ranch management system.
  RanchManagementSystem _ranchManagementSystem;
  //! A room system.
  RoomSystem _roomSystem;
  //! A matchmaking system.
  MatchmakingSystem _matchmakingSystem;
  //! A reward system.
  RewardSystem _rewardSystem;

  //! A thread for telemetry.
  std::thread _telemetryThread;
  //! Telemetry.
  Telemetry _telemetry;

  //! The genetics calculation system.
  Genetics _genetics;
  //! The breeding market system.
  BreedingMarket _breedingMarket;
};

} // namespace server

#endif //INSTANCE_HPP
