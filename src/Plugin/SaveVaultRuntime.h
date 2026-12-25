// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SaveVault/Config.h"

#include <filesystem>
#include <string_view>

namespace SaveVault::Plugin
{
	void Initialize(const Config& a_config, const std::filesystem::path& a_dataDir);
	void OnDataLoaded();
	void OnSaveGame(std::string_view a_saveName);
	void OnPreLoadGame();
	void OnPostLoadGame();
	void OnNewGame();
	void Shutdown();
}
