// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/VaultRotator.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace SaveVault
{
	namespace
	{
		std::string ToLower(std::string_view a_sv)
		{
			std::string out;
			out.reserve(a_sv.size());
			for (const char ch : a_sv) {
				out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
			}
			return out;
		}

		bool IsManagedPrefix(std::string_view a_stemLower) noexcept
		{
			return a_stemLower.starts_with("savevault_");
		}

		bool IsMilestoneStem(std::string_view a_stemLower) noexcept
		{
			return a_stemLower.ends_with("_milestone");
		}
	}

	RotationResult RotateVaultSaves(
		const std::filesystem::path& a_savesDir,
		const Config&                a_config,
		bool                         a_latestSaveHealthy)
	{
		RotationResult res{};
		if (!a_latestSaveHealthy) {
			res.skippedDueToUnhealthy = true;
			return res;
		}

		std::error_code ec;
		if (!std::filesystem::exists(a_savesDir, ec) || !std::filesystem::is_directory(a_savesDir, ec)) {
			return res;
		}

		struct SaveEntry
		{
			std::filesystem::path          essPath;
			std::filesystem::file_time_type writeTime{};
		};

		std::vector<SaveEntry> rotating;
		std::vector<std::filesystem::path> cosaves;

		for (const auto& entry : std::filesystem::directory_iterator(a_savesDir, ec)) {
			if (!entry.is_regular_file(ec)) {
				continue;
			}
			const auto&       path = entry.path();
			const std::string ext = ToLower(path.extension().string());
			const std::string stemLower = ToLower(path.stem().string());
			if (!IsManagedPrefix(stemLower)) {
				continue;
			}

			if (ext == ".ess") {
				if (a_config.keepMilestones && IsMilestoneStem(stemLower)) {
					continue;
				}
				std::error_code wtEc;
				const auto      wt = entry.last_write_time(wtEc);
				rotating.push_back(SaveEntry{ path, wt });
			} else if (ext == ".skse") {
				cosaves.push_back(path);
			}
		}

		std::sort(rotating.begin(), rotating.end(), [](const SaveEntry& a, const SaveEntry& b) {
			if (a.writeTime != b.writeTime) {
				return a.writeTime > b.writeTime;
			}
			return a.essPath.filename().string() > b.essPath.filename().string();
		});

		if (rotating.size() <= a_config.maxRotatingSaves) {
			res.keptCount = rotating.size();
		} else {
			res.keptCount = a_config.maxRotatingSaves;
			for (std::size_t i = a_config.maxRotatingSaves; i < rotating.size(); ++i) {
				std::filesystem::path cosave = rotating[i].essPath;
				cosave.replace_extension(".skse");

				std::error_code rmEc;
				if (std::filesystem::remove(rotating[i].essPath, rmEc)) {
					++res.deletedEssCount;
				}
				if (std::filesystem::exists(cosave, rmEc) && std::filesystem::remove(cosave, rmEc)) {
					++res.deletedCosaveCount;
				}
			}
		}

		if (a_config.deleteOrphanCosaves) {
			for (const auto& cs : cosaves) {
				std::error_code chkEc;
				if (!std::filesystem::exists(cs, chkEc)) {
					continue;  // already removed alongside its .ess
				}
				std::filesystem::path matchingEss = cs;
				matchingEss.replace_extension(".ess");
				if (!std::filesystem::exists(matchingEss, chkEc)) {
					if (std::filesystem::remove(cs, chkEc)) {
						++res.deletedCosaveCount;
					}
				}
			}
		}

		return res;
	}
}
