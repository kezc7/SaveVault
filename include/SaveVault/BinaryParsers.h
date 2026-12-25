// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace SaveVault
{
	struct EssParseResult
	{
		bool          valid{ false };
		std::string   error;
		std::uint64_t fileSizeBytes{ 0 };
		std::uint32_t version{ 0 };
		std::uint32_t saveNumber{ 0 };
		std::uint32_t playerLevel{ 0 };
		std::uint32_t shotWidth{ 0 };
		std::uint32_t shotHeight{ 0 };
		std::uint16_t compressionType{ 0 };
		std::uint64_t screenshotBytes{ 0 };
		std::uint32_t uncompressedBodyBytes{ 0 };
		std::uint32_t compressedBodyBytes{ 0 };
		std::string   playerName;
		std::string   playerLocation;
		std::string   gameDate;
		std::string   playerRaceEditorId;
	};

	struct SksePluginBlock
	{
		std::uint32_t uniqueId{ 0 };
		std::string   tag;
		std::string   friendlyName;
		std::uint32_t numChunks{ 0 };
		std::uint32_t totalPayloadBytes{ 0 };
		std::uint32_t totalBlockBytes{ 0 };
	};

	struct SkseCosaveParseResult
	{
		bool                         valid{ false };
		bool                         present{ false };
		std::string                  error;
		std::uint64_t                fileSizeBytes{ 0 };
		std::uint32_t                formatVersion{ 0 };
		std::uint32_t                skseVersion{ 0 };
		std::uint32_t                runtimeVersion{ 0 };
		std::uint32_t                numPlugins{ 0 };
		std::vector<SksePluginBlock> plugins;
	};

	[[nodiscard]] std::string      FormatPluginTag(std::uint32_t a_uniqueId);
	[[nodiscard]] std::string_view LookupFriendlyPluginName(std::string_view a_tag) noexcept;

	[[nodiscard]] EssParseResult        ParseEssBuffer(std::span<const std::uint8_t> a_bytes);
	[[nodiscard]] EssParseResult        ParseEssFile(const std::filesystem::path& a_path);
	[[nodiscard]] SkseCosaveParseResult ParseSkseCosaveBuffer(std::span<const std::uint8_t> a_bytes);
	[[nodiscard]] SkseCosaveParseResult ParseSkseCosaveFile(const std::filesystem::path& a_path);
}
