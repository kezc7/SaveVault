// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace SaveVault
{
	struct Config
	{
		// [General]
		bool          enabled{ true };
		bool          showNotifications{ true };
		bool          autoSaveTimer{ true };
		std::uint32_t intervalMinutes{ 10 };
		bool          saveAfterCombat{ true };
		float         postCombatSettleSeconds{ 6.0f };
		bool          saveOnLocationChange{ true };
		std::uint32_t minLocationSaveMinutes{ 5 };
		float         cellSettleSeconds{ 5.0f };
		bool          saveOnLevelUp{ true };

		// [Safety]
		std::uint32_t maxPapyrusRunningStacks{ 40 };
		std::uint32_t maxPapyrusWaitingMessages{ 150 };
		float         maxFrameTimeMs{ 45.0f };
		std::uint32_t minSecondsBetweenSaves{ 45 };

		// [Vault]
		std::uint32_t maxRotatingSaves{ 15 };
		bool          deleteOrphanCosaves{ true };
		bool          keepMilestones{ true };

		// [Forensics]
		bool  verifySaves{ true };
		float essBloatWarnMB{ 2.0f };
		float cosaveBloatWarnMB{ 0.50f };
		float pluginJumpWarnKB{ 256.0f };

		// [Hotkeys]
		std::uint32_t safeSaveKey{ 0x42 };  // DX scancode 66 = F8

		// [Diagnostics]
		std::uint32_t logLevel{ 2 };  // 0=trace, 1=debug, 2=info, 3=warn, 4=error
	};

	[[nodiscard]] Config ParseConfigText(std::string_view a_text);
	[[nodiscard]] Config LoadConfigFile(const std::filesystem::path& a_path);
}
