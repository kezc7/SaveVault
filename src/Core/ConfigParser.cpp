// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/Config.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

namespace SaveVault
{
	namespace
	{
		std::string_view Trim(std::string_view a_sv) noexcept
		{
			while (!a_sv.empty() && std::isspace(static_cast<unsigned char>(a_sv.front()))) {
				a_sv.remove_prefix(1);
			}
			while (!a_sv.empty() && std::isspace(static_cast<unsigned char>(a_sv.back()))) {
				a_sv.remove_suffix(1);
			}
			return a_sv;
		}

		std::string ToLower(std::string_view a_sv)
		{
			std::string out;
			out.reserve(a_sv.size());
			for (const char ch : a_sv) {
				out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
			}
			return out;
		}

		std::string_view StripComment(std::string_view a_line) noexcept
		{
			const auto semi = a_line.find(';');
			const auto hash = a_line.find('#');
			const auto pos = std::min(semi, hash);
			return (pos == std::string_view::npos) ? a_line : a_line.substr(0, pos);
		}

		bool ParseBool(std::string_view a_val, bool a_fallback)
		{
			const std::string lower = ToLower(Trim(a_val));
			if (lower == "true" || lower == "1" || lower == "yes" || lower == "on") {
				return true;
			}
			if (lower == "false" || lower == "0" || lower == "no" || lower == "off") {
				return false;
			}
			return a_fallback;
		}

		std::uint32_t ParseUintClamped(
			std::string_view a_val,
			std::uint32_t    a_fallback,
			std::uint32_t    a_min,
			std::uint32_t    a_max) noexcept
		{
			const auto trimmed = Trim(a_val);
			if (trimmed.empty()) {
				return a_fallback;
			}
			std::uint64_t parsed = 0;
			const auto [ptr, ec] = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), parsed);
			if (ec != std::errc{} || ptr != trimmed.data() + trimmed.size()) {
				if (ec == std::errc::result_out_of_range) {
					return a_max;
				}
				return a_fallback;
			}
			return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(parsed, a_min, a_max));
		}

		float ParseFloatClamped(
			std::string_view a_val,
			float            a_fallback,
			float            a_min,
			float            a_max)
		{
			const std::string str{ Trim(a_val) };
			if (str.empty()) {
				return a_fallback;
			}
			try {
				std::size_t idx = 0;
				const float parsed = std::stof(str, &idx);
				if (idx != str.size() || !std::isfinite(parsed)) {
					return a_fallback;
				}
				return std::clamp(parsed, a_min, a_max);
			} catch (...) {
				return a_fallback;
			}
		}
	}

	Config ParseConfigText(std::string_view a_text)
	{
		Config      cfg{};
		std::string section;

		std::size_t pos = 0;
		while (pos <= a_text.size()) {
			const auto       nl = a_text.find('\n', pos);
			std::string_view line = (nl == std::string_view::npos)
			                            ? a_text.substr(pos)
			                            : a_text.substr(pos, nl - pos);
			if (!line.empty() && line.back() == '\r') {
				line.remove_suffix(1);
			}
			pos = (nl == std::string_view::npos) ? a_text.size() + 1 : nl + 1;

			line = Trim(StripComment(line));
			if (line.empty()) {
				continue;
			}

			if (line.front() == '[' && line.back() == ']') {
				section = ToLower(Trim(line.substr(1, line.size() - 2)));
				continue;
			}

			const auto eq = line.find('=');
			if (eq == std::string_view::npos) {
				continue;
			}

			const std::string      key = ToLower(Trim(line.substr(0, eq)));
			const std::string_view val = Trim(line.substr(eq + 1));

			if (section == "general" || section.empty()) {
				if (key == "benabled") {
					cfg.enabled = ParseBool(val, cfg.enabled);
				} else if (key == "bshownotifications") {
					cfg.showNotifications = ParseBool(val, cfg.showNotifications);
				} else if (key == "bautosavetimer") {
					cfg.autoSaveTimer = ParseBool(val, cfg.autoSaveTimer);
				} else if (key == "uintervalminutes") {
					cfg.intervalMinutes = ParseUintClamped(val, cfg.intervalMinutes, 1, 120);
				} else if (key == "bsaveaftercombat") {
					cfg.saveAfterCombat = ParseBool(val, cfg.saveAfterCombat);
				} else if (key == "fpostcombatsettleseconds") {
					cfg.postCombatSettleSeconds = ParseFloatClamped(val, cfg.postCombatSettleSeconds, 1.0f, 60.0f);
				} else if (key == "bsaveonlocationchange") {
					cfg.saveOnLocationChange = ParseBool(val, cfg.saveOnLocationChange);
				} else if (key == "uminlocationsaveminutes") {
					cfg.minLocationSaveMinutes = ParseUintClamped(val, cfg.minLocationSaveMinutes, 1, 60);
				} else if (key == "fcellsettleseconds") {
					cfg.cellSettleSeconds = ParseFloatClamped(val, cfg.cellSettleSeconds, 1.0f, 30.0f);
				} else if (key == "bsaveonlevelup") {
					cfg.saveOnLevelUp = ParseBool(val, cfg.saveOnLevelUp);
				}
			}

			if (section == "safety" || section.empty()) {
				if (key == "umaxpapyrusrunningstacks") {
					cfg.maxPapyrusRunningStacks = ParseUintClamped(val, cfg.maxPapyrusRunningStacks, 5, 500);
				} else if (key == "umaxpapyruswaitingmessages") {
					cfg.maxPapyrusWaitingMessages = ParseUintClamped(val, cfg.maxPapyrusWaitingMessages, 10, 2000);
				} else if (key == "fmaxframetimems") {
					cfg.maxFrameTimeMs = ParseFloatClamped(val, cfg.maxFrameTimeMs, 16.0f, 200.0f);
				} else if (key == "uminsecondsbetweensaves") {
					cfg.minSecondsBetweenSaves = ParseUintClamped(val, cfg.minSecondsBetweenSaves, 10, 600);
				}
			}

			if (section == "vault" || section.empty()) {
				if (key == "umaxrotatingsaves") {
					cfg.maxRotatingSaves = ParseUintClamped(val, cfg.maxRotatingSaves, 2, 100);
				} else if (key == "bdeleteorphancosaves") {
					cfg.deleteOrphanCosaves = ParseBool(val, cfg.deleteOrphanCosaves);
				} else if (key == "bkeepmilestones") {
					cfg.keepMilestones = ParseBool(val, cfg.keepMilestones);
				}
			}

			if (section == "forensics" || section.empty()) {
				if (key == "bverifysaves") {
					cfg.verifySaves = ParseBool(val, cfg.verifySaves);
				} else if (key == "fessbloatwarnmb") {
					cfg.essBloatWarnMB = ParseFloatClamped(val, cfg.essBloatWarnMB, 0.25f, 50.0f);
				} else if (key == "fcosavebloatwarnmb") {
					cfg.cosaveBloatWarnMB = ParseFloatClamped(val, cfg.cosaveBloatWarnMB, 0.05f, 25.0f);
				} else if (key == "fpluginjumpwarnkb") {
					cfg.pluginJumpWarnKB = ParseFloatClamped(val, cfg.pluginJumpWarnKB, 16.0f, 16384.0f);
				}
			}

			if (section == "hotkeys" || section.empty()) {
				if (key == "usafesavekey") {
					cfg.safeSaveKey = ParseUintClamped(val, cfg.safeSaveKey, 1, 255);
				}
			}

			if (section == "diagnostics" || section.empty()) {
				if (key == "uloglevel") {
					cfg.logLevel = ParseUintClamped(val, cfg.logLevel, 0, 4);
				}
			}
		}

		return cfg;
	}

	Config LoadConfigFile(const std::filesystem::path& a_path)
	{
		std::ifstream file(a_path, std::ios::binary);
		if (!file) {
			return Config{};
		}
		std::ostringstream ss;
		ss << file.rdbuf();
		return ParseConfigText(ss.str());
	}
}
