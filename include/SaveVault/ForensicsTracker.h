// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SaveVault/BinaryParsers.h"
#include "SaveVault/Config.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace SaveVault
{
	enum class SaveHealth
	{
		Healthy,
		WarningBloat,
		CorruptTruncated
	};

	[[nodiscard]] std::string_view HealthToString(SaveHealth a_health) noexcept;

	struct PluginDelta
	{
		std::string   tag;
		std::string   friendlyName;
		std::uint64_t bytes{ 0 };
		std::int64_t  deltaBytes{ 0 };
	};

	struct SaveInspectionRecord
	{
		std::string              saveName;
		std::string              timestampIso;
		SaveHealth               health{ SaveHealth::Healthy };
		EssParseResult           ess;
		SkseCosaveParseResult    cosave;
		std::int64_t             essDeltaBytes{ 0 };
		std::int64_t             cosaveDeltaBytes{ 0 };
		std::vector<PluginDelta> topPlugins;
		std::vector<PluginDelta> topGrowthPlugins;
		std::vector<std::string> warnings;
	};

	class ForensicsTracker
	{
	public:
		static constexpr std::size_t kMaxHistory = 64;

		SaveInspectionRecord InspectAndRecord(
			std::string_view             a_saveName,
			const std::filesystem::path& a_essPath,
			const std::filesystem::path& a_cosavePath,
			const Config&                a_config,
			std::string_view             a_timestampIso);

		bool SaveHistoryJson(const std::filesystem::path& a_path) const;
		bool LoadHistoryJson(const std::filesystem::path& a_path);
		bool ExportMarkdownReport(const std::filesystem::path& a_path) const;

		[[nodiscard]] const std::vector<SaveInspectionRecord>& History() const noexcept { return history_; }
		[[nodiscard]] const SaveInspectionRecord* Latest() const noexcept
		{
			return history_.empty() ? nullptr : &history_.back();
		}

	private:
		std::vector<SaveInspectionRecord> history_;
	};
}
