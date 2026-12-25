// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SaveVault/Config.h"

#include <cstddef>
#include <filesystem>

namespace SaveVault
{
	struct RotationResult
	{
		std::size_t deletedEssCount{ 0 };
		std::size_t deletedCosaveCount{ 0 };
		std::size_t keptCount{ 0 };
		bool        skippedDueToUnhealthy{ false };
	};

	[[nodiscard]] RotationResult RotateVaultSaves(
		const std::filesystem::path& a_savesDir,
		const Config&                a_config,
		bool                         a_latestSaveHealthy);
}
