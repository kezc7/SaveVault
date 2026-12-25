// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/ForensicsTracker.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

namespace SaveVault
{
	namespace
	{
		using json = nlohmann::json;

		std::string HealthBadge(SaveHealth a_h)
		{
			switch (a_h) {
			case SaveHealth::Healthy:
				return "HEALTHY";
			case SaveHealth::WarningBloat:
				return "BLOAT_WARN";
			case SaveHealth::CorruptTruncated:
				return "CORRUPT";
			}
			return "HEALTHY";
		}
	}

	std::string_view HealthToString(SaveHealth a_health) noexcept
	{
		switch (a_health) {
		case SaveHealth::Healthy:
			return "Healthy";
		case SaveHealth::WarningBloat:
			return "WarningBloat";
		case SaveHealth::CorruptTruncated:
			return "CorruptTruncated";
		}
		return "Healthy";
	}

	SaveInspectionRecord ForensicsTracker::InspectAndRecord(
		std::string_view             a_saveName,
		const std::filesystem::path& a_essPath,
		const std::filesystem::path& a_cosavePath,
		const Config&                a_config,
		std::string_view             a_timestampIso)
	{
		SaveInspectionRecord rec{};
		rec.saveName = std::string{ a_saveName };
		rec.timestampIso = std::string{ a_timestampIso };
		rec.ess = ParseEssFile(a_essPath);
		rec.cosave = ParseSkseCosaveFile(a_cosavePath);

		if (!rec.ess.valid) {
			rec.health = SaveHealth::CorruptTruncated;
			rec.warnings.push_back("Corrupt/invalid .ess: " + rec.ess.error);
		}
		if (rec.cosave.present && !rec.cosave.valid) {
			rec.health = SaveHealth::CorruptTruncated;
			rec.warnings.push_back("Corrupt/invalid .skse cosave: " + rec.cosave.error);
		}

		// Compare against most recent non-corrupt record for delta & bloat attribution.
		const SaveInspectionRecord* prev = nullptr;
		for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
			if (it->health != SaveHealth::CorruptTruncated) {
				prev = &(*it);
				break;
			}
		}

		if (prev && rec.ess.valid) {
			rec.essDeltaBytes = static_cast<std::int64_t>(rec.ess.fileSizeBytes) -
			                    static_cast<std::int64_t>(prev->ess.fileSizeBytes);
		}
		if (prev && rec.cosave.present && rec.cosave.valid) {
			rec.cosaveDeltaBytes = static_cast<std::int64_t>(rec.cosave.fileSizeBytes) -
			                       static_cast<std::int64_t>(prev->cosave.fileSizeBytes);
		}

		std::map<std::string, std::uint64_t> prevPluginSizes;
		if (prev) {
			for (const auto& p : prev->topPlugins) {
				prevPluginSizes[p.tag] = p.bytes;
			}
			for (const auto& p : prev->cosave.plugins) {
				prevPluginSizes[p.tag] = p.totalBlockBytes;
			}
		}

		if (rec.cosave.present && rec.cosave.valid) {
			std::vector<PluginDelta> all;
			all.reserve(rec.cosave.plugins.size());
			for (const auto& p : rec.cosave.plugins) {
				const auto          prevIt = prevPluginSizes.find(p.tag);
				const std::uint64_t prevBytes = (prevIt != prevPluginSizes.end()) ? prevIt->second : 0;
				const std::int64_t  delta = prev ? (static_cast<std::int64_t>(p.totalBlockBytes) -
                                                   static_cast<std::int64_t>(prevBytes))
				                                 : 0;
				all.push_back(PluginDelta{ p.tag, p.friendlyName, p.totalBlockBytes, delta });
			}

			rec.topPlugins = all;
			std::sort(rec.topPlugins.begin(), rec.topPlugins.end(), [](const PluginDelta& a, const PluginDelta& b) {
				return a.bytes > b.bytes;
			});
			if (rec.topPlugins.size() > 10) {
				rec.topPlugins.resize(10);
			}

			rec.topGrowthPlugins = all;
			std::sort(rec.topGrowthPlugins.begin(), rec.topGrowthPlugins.end(), [](const PluginDelta& a, const PluginDelta& b) {
				return a.deltaBytes > b.deltaBytes;
			});
			if (rec.topGrowthPlugins.size() > 5) {
				rec.topGrowthPlugins.resize(5);
			}
		}

		// Bloat checks (only upgrade from Healthy to WarningBloat, never downgrade Corrupt).
		if (rec.health == SaveHealth::Healthy) {
			const std::int64_t essThresh = static_cast<std::int64_t>(a_config.essBloatWarnMB * 1024.0f * 1024.0f);
			const std::int64_t cosaveThresh = static_cast<std::int64_t>(a_config.cosaveBloatWarnMB * 1024.0f * 1024.0f);
			const std::int64_t pluginThresh = static_cast<std::int64_t>(a_config.pluginJumpWarnKB * 1024.0f);

			if (rec.essDeltaBytes >= essThresh) {
				rec.health = SaveHealth::WarningBloat;
				std::ostringstream msg;
				msg << ".ess grew +" << std::fixed << std::setprecision(2)
				    << (static_cast<double>(rec.essDeltaBytes) / (1024.0 * 1024.0)) << " MB";
				rec.warnings.push_back(msg.str());
			}
			if (rec.cosaveDeltaBytes >= cosaveThresh) {
				rec.health = SaveHealth::WarningBloat;
				std::ostringstream msg;
				msg << ".skse cosave grew +" << std::fixed << std::setprecision(2)
				    << (static_cast<double>(rec.cosaveDeltaBytes) / (1024.0 * 1024.0)) << " MB";
				rec.warnings.push_back(msg.str());
			}
			if (!rec.topGrowthPlugins.empty() && rec.topGrowthPlugins.front().deltaBytes >= pluginThresh) {
				rec.health = SaveHealth::WarningBloat;
				const auto&        offender = rec.topGrowthPlugins.front();
				std::ostringstream msg;
				msg << "Plugin " << offender.tag;
				if (!offender.friendlyName.empty()) {
					msg << " (" << offender.friendlyName << ")";
				}
				msg << " jumped +" << std::fixed << std::setprecision(1)
				    << (static_cast<double>(offender.deltaBytes) / 1024.0) << " KB";
				rec.warnings.push_back(msg.str());
			}
		}

		history_.push_back(rec);
		if (history_.size() > kMaxHistory) {
			history_.erase(history_.begin());
		}

		return rec;
	}

	bool ForensicsTracker::SaveHistoryJson(const std::filesystem::path& a_path) const
	{
		std::error_code ec;
		if (a_path.has_parent_path()) {
			std::filesystem::create_directories(a_path.parent_path(), ec);
		}

		json arr = json::array();
		for (const auto& r : history_) {
			json plugins = json::array();
			for (const auto& p : r.topPlugins) {
				plugins.push_back({
					{ "tag", p.tag },
					{ "friendlyName", p.friendlyName },
					{ "bytes", p.bytes },
					{ "deltaBytes", p.deltaBytes },
				});
			}
			arr.push_back({
				{ "saveName", r.saveName },
				{ "timestampIso", r.timestampIso },
				{ "health", HealthBadge(r.health) },
				{ "essValid", r.ess.valid },
				{ "essBytes", r.ess.fileSizeBytes },
				{ "essDeltaBytes", r.essDeltaBytes },
				{ "playerName", r.ess.playerName },
				{ "playerLocation", r.ess.playerLocation },
				{ "playerLevel", r.ess.playerLevel },
				{ "cosavePresent", r.cosave.present },
				{ "cosaveValid", r.cosave.valid },
				{ "cosaveBytes", r.cosave.fileSizeBytes },
				{ "cosaveDeltaBytes", r.cosaveDeltaBytes },
				{ "topPlugins", std::move(plugins) },
				{ "warnings", r.warnings },
			});
		}

		json root{ { "schema", 1 }, { "history", std::move(arr) } };
		std::filesystem::path tmp = a_path;
		tmp += ".tmp";

		{
			std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
			if (!out) {
				return false;
			}
			out << root.dump(2);
			out.flush();
			if (!out) {
				return false;
			}
		}

		std::filesystem::rename(tmp, a_path, ec);
		if (ec) {
			std::filesystem::remove(a_path, ec);
			ec.clear();
			std::filesystem::rename(tmp, a_path, ec);
		}
		return !ec;
	}

	bool ForensicsTracker::LoadHistoryJson(const std::filesystem::path& a_path)
	{
		std::ifstream in(a_path, std::ios::binary);
		if (!in) {
			return false;
		}
		json root;
		try {
			in >> root;
		} catch (...) {
			return false;
		}
		if (!root.is_object() || !root.contains("history") || !root["history"].is_array()) {
			return false;
		}

		history_.clear();
		for (const auto& j : root["history"]) {
			if (!j.is_object()) {
				continue;
			}
			SaveInspectionRecord r{};
			r.saveName = j.value("saveName", "");
			r.timestampIso = j.value("timestampIso", "");
			const std::string h = j.value("health", "HEALTHY");
			if (h == "CORRUPT") {
				r.health = SaveHealth::CorruptTruncated;
			} else if (h == "BLOAT_WARN") {
				r.health = SaveHealth::WarningBloat;
			} else {
				r.health = SaveHealth::Healthy;
			}
			r.ess.valid = j.value("essValid", true);
			r.ess.fileSizeBytes = j.value("essBytes", static_cast<std::uint64_t>(0));
			r.essDeltaBytes = j.value("essDeltaBytes", static_cast<std::int64_t>(0));
			r.ess.playerName = j.value("playerName", "");
			r.ess.playerLocation = j.value("playerLocation", "");
			r.ess.playerLevel = j.value("playerLevel", 0u);
			r.cosave.present = j.value("cosavePresent", false);
			r.cosave.valid = j.value("cosaveValid", true);
			r.cosave.fileSizeBytes = j.value("cosaveBytes", static_cast<std::uint64_t>(0));
			r.cosaveDeltaBytes = j.value("cosaveDeltaBytes", static_cast<std::int64_t>(0));

			if (j.contains("topPlugins") && j["topPlugins"].is_array()) {
				for (const auto& pj : j["topPlugins"]) {
					r.topPlugins.push_back(PluginDelta{
						pj.value("tag", ""),
						pj.value("friendlyName", ""),
						pj.value("bytes", static_cast<std::uint64_t>(0)),
						pj.value("deltaBytes", static_cast<std::int64_t>(0)),
					});
				}
			}
			if (j.contains("warnings") && j["warnings"].is_array()) {
				for (const auto& w : j["warnings"]) {
					if (w.is_string()) {
						r.warnings.push_back(w.get<std::string>());
					}
				}
			}
			history_.push_back(std::move(r));
		}
		return true;
	}

	bool ForensicsTracker::ExportMarkdownReport(const std::filesystem::path& a_path) const
	{
		std::error_code ec;
		if (a_path.has_parent_path()) {
			std::filesystem::create_directories(a_path.parent_path(), ec);
		}
		std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
		if (!out) {
			return false;
		}

		out << "# SaveVault Integrity & Co-Save Forensics Report\n\n";
		out << "- **Inspected saves in history:** " << history_.size() << "\n\n";

		if (history_.empty()) {
			out << "_No saves inspected yet._\n";
			return true;
		}

		out << "| Save | Health | .ess (MB) | .ess Delta | .skse (KB) | .skse Delta | Warnings |\n";
		out << "| --- | --- | ---: | ---: | ---: | ---: | --- |\n";
		out << std::fixed << std::setprecision(2);
		for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
			const auto& r = *it;
			out << "| `" << r.saveName << "` | **" << HealthBadge(r.health) << "**"
			    << " | " << (static_cast<double>(r.ess.fileSizeBytes) / (1024.0 * 1024.0))
			    << " | " << (static_cast<double>(r.essDeltaBytes) / (1024.0 * 1024.0))
			    << " | " << (static_cast<double>(r.cosave.fileSizeBytes) / 1024.0)
			    << " | " << (static_cast<double>(r.cosaveDeltaBytes) / 1024.0)
			    << " | ";
			if (r.warnings.empty()) {
				out << "-";
			} else {
				for (std::size_t i = 0; i < r.warnings.size(); ++i) {
					if (i > 0) {
						out << "; ";
					}
					out << r.warnings[i];
				}
			}
			out << " |\n";
		}

		const auto& latest = history_.back();
		if (!latest.topPlugins.empty()) {
			out << "\n## Top `.skse` Co-Save Plugins (Latest Save: `" << latest.saveName << "`)\n\n";
			out << "| Tag | Plugin | Size (KB) | Delta (KB) |\n";
			out << "| --- | --- | ---: | ---: |\n";
			for (const auto& p : latest.topPlugins) {
				out << "| `" << p.tag << "` | "
				    << (p.friendlyName.empty() ? "-" : p.friendlyName)
				    << " | " << (static_cast<double>(p.bytes) / 1024.0)
				    << " | " << (static_cast<double>(p.deltaBytes) / 1024.0) << " |\n";
			}
		}

		return static_cast<bool>(out);
	}
}
