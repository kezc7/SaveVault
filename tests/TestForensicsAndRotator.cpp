// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/ForensicsTracker.h"
#include "SaveVault/VaultRotator.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
	template <class T>
	void AppendVal(std::vector<std::uint8_t>& a_buf, T a_val)
	{
		const auto* p = reinterpret_cast<const std::uint8_t*>(&a_val);
		a_buf.insert(a_buf.end(), p, p + sizeof(T));
	}

	void AppendWString(std::vector<std::uint8_t>& a_buf, std::string_view a_s)
	{
		AppendVal<std::uint16_t>(a_buf, static_cast<std::uint16_t>(a_s.size()));
		a_buf.insert(a_buf.end(), a_s.begin(), a_s.end());
	}

	void WriteEssFile(const std::filesystem::path& a_path, std::uint32_t a_bodyBytes)
	{
		std::vector<std::uint8_t> header;
		AppendVal<std::uint32_t>(header, 12);
		AppendVal<std::uint32_t>(header, 1);
		AppendWString(header, "Hero");
		AppendVal<std::uint32_t>(header, 10);
		AppendWString(header, "Whiterun");
		AppendWString(header, "001.00.00");
		AppendWString(header, "NordRace");
		AppendVal<std::uint16_t>(header, 0);
		AppendVal<float>(header, 0.0f);
		AppendVal<float>(header, 100.0f);
		AppendVal<std::uint64_t>(header, 1);
		AppendVal<std::uint32_t>(header, 2);
		AppendVal<std::uint32_t>(header, 2);
		AppendVal<std::uint16_t>(header, 2);

		std::vector<std::uint8_t> buf;
		const std::string_view    magic = "TESV_SAVEGAME";
		buf.insert(buf.end(), magic.begin(), magic.end());
		AppendVal<std::uint32_t>(buf, static_cast<std::uint32_t>(header.size()));
		buf.insert(buf.end(), header.begin(), header.end());
		buf.resize(buf.size() + 16, 0);
		AppendVal<std::uint32_t>(buf, a_bodyBytes * 2);
		AppendVal<std::uint32_t>(buf, a_bodyBytes);
		buf.resize(buf.size() + a_bodyBytes, 0x11);

		std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
	}

	void WriteSkseFile(const std::filesystem::path& a_path, std::uint32_t a_skeeBytes, std::uint32_t a_jconBytes)
	{
		std::vector<std::uint8_t> buf;
		AppendVal<std::uint32_t>(buf, 0x534B5345u);
		AppendVal<std::uint32_t>(buf, 1);
		AppendVal<std::uint32_t>(buf, 0x0202060);
		AppendVal<std::uint32_t>(buf, 0x01064920);
		AppendVal<std::uint32_t>(buf, 2);

		auto emit = [&](std::uint32_t uid, std::uint32_t payload) {
			AppendVal<std::uint32_t>(buf, uid);
			AppendVal<std::uint32_t>(buf, 1);
			AppendVal<std::uint32_t>(buf, 12u + payload);
			AppendVal<std::uint32_t>(buf, 0x43484E4Bu);
			AppendVal<std::uint32_t>(buf, 1);
			AppendVal<std::uint32_t>(buf, payload);
			buf.resize(buf.size() + payload, 0x33);
		};
		emit(0x534B4545u, a_skeeBytes);  // SKEE
		emit(0x4A434F4Eu, a_jconBytes);  // JCON

		std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
		out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
	}
}

TEST_CASE("ForensicsTracker detects bloat, attributes top plugin jump, catches corruption, and persists report", "[Forensics]")
{
	const auto dir = std::filesystem::temp_directory_path() / "savevault_test_forensics";
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir, ec);

	SaveVault::Config cfg{};
	cfg.essBloatWarnMB = 2.0f;
	cfg.cosaveBloatWarnMB = 0.5f;
	cfg.pluginJumpWarnKB = 256.0f;

	SaveVault::ForensicsTracker tracker;

	// Save 1: Healthy baseline.
	const auto ess1 = dir / "s1.ess";
	const auto skse1 = dir / "s1.skse";
	WriteEssFile(ess1, 512 * 1024);
	WriteSkseFile(skse1, 64 * 1024, 32 * 1024);
	const auto r1 = tracker.InspectAndRecord("s1", ess1, skse1, cfg, "2026-12-25T12:00:00");
	CHECK(r1.health == SaveVault::SaveHealth::Healthy);

	// Save 2: Bloated (+3 MB .ess, +600 KB SKEE).
	const auto ess2 = dir / "s2.ess";
	const auto skse2 = dir / "s2.skse";
	WriteEssFile(ess2, 3584 * 1024);
	WriteSkseFile(skse2, 664 * 1024, 32 * 1024);
	const auto r2 = tracker.InspectAndRecord("s2", ess2, skse2, cfg, "2026-12-25T12:10:00");
	CHECK(r2.health == SaveVault::SaveHealth::WarningBloat);
	REQUIRE(!r2.topGrowthPlugins.empty());
	CHECK(r2.topGrowthPlugins[0].tag == "SKEE");
	CHECK(r2.topGrowthPlugins[0].friendlyName == "RaceMenu / NiOverride");
	CHECK(r2.warnings.size() == 3);

	// Save 3: Truncated corrupt save.
	const auto ess3 = dir / "s3.ess";
	const auto skse3 = dir / "s3.skse";
	{
		std::ofstream out(ess3, std::ios::binary | std::ios::trunc);
		out << "TESV_SAVEGAME_BROKEN";
	}
	WriteSkseFile(skse3, 1024, 1024);
	const auto r3 = tracker.InspectAndRecord("s3", ess3, skse3, cfg, "2026-12-25T12:20:00");
	CHECK(r3.health == SaveVault::SaveHealth::CorruptTruncated);

	// JSON round-trip + Markdown report.
	const auto histPath = dir / "save_history.json";
	const auto repPath = dir / "SaveVault_Report.md";
	REQUIRE(tracker.SaveHistoryJson(histPath));

	SaveVault::ForensicsTracker reloaded;
	REQUIRE(reloaded.LoadHistoryJson(histPath));
	REQUIRE(reloaded.History().size() == 3);
	CHECK(reloaded.History()[1].health == SaveVault::SaveHealth::WarningBloat);
	CHECK(reloaded.History()[2].health == SaveVault::SaveHealth::CorruptTruncated);

	REQUIRE(reloaded.ExportMarkdownReport(repPath));
	{
		std::ifstream      in(repPath);
		std::ostringstream ss;
		ss << in.rdbuf();
		CHECK(ss.str().find("RaceMenu / NiOverride") != std::string::npos);
		CHECK(ss.str().find("CORRUPT") != std::string::npos);
	}

	std::filesystem::remove_all(dir, ec);
}

TEST_CASE("VaultRotator protects manual/milestone saves, cleans orphans, and pauses on corruption", "[Rotator]")
{
	const auto dir = std::filesystem::temp_directory_path() / "savevault_test_rotator";
	std::error_code ec;
	std::filesystem::remove_all(dir, ec);
	std::filesystem::create_directories(dir, ec);

	auto touch = [&](const std::string& a_name, std::uint64_t a_offsetSec) {
		const auto p = dir / a_name;
		{
			std::ofstream out(p, std::ios::binary | std::ios::trunc);
			out << "data";
		}
		const auto ft = std::filesystem::file_time_type::clock::now() + std::chrono::seconds(a_offsetSec);
		std::filesystem::last_write_time(p, ft, ec);
	};

	// Create 4 rotating saves + matching .skse, 1 milestone, 1 manual save, 1 orphan .skse.
	touch("SaveVault_Hero_A_Lv1_1.ess", 10);
	touch("SaveVault_Hero_A_Lv1_1.skse", 10);
	touch("SaveVault_Hero_A_Lv1_2.ess", 20);
	touch("SaveVault_Hero_A_Lv1_2.skse", 20);
	touch("SaveVault_Hero_A_Lv1_3.ess", 30);
	touch("SaveVault_Hero_A_Lv1_3.skse", 30);
	touch("SaveVault_Hero_A_Lv1_4.ess", 40);
	touch("SaveVault_Hero_A_Lv1_4.skse", 40);
	touch("SaveVault_Hero_A_Lv2_5_MILESTONE.ess", 5);
	touch("ManualSave_001.ess", 1);
	touch("SaveVault_Orphan_Old.skse", 2);

	SaveVault::Config cfg{};
	cfg.maxRotatingSaves = 2;
	cfg.keepMilestones = true;
	cfg.deleteOrphanCosaves = true;

	// If latest save is unhealthy -> MUST delete NOTHING!
	const auto skipped = SaveVault::RotateVaultSaves(dir, cfg, false);
	CHECK(skipped.skippedDueToUnhealthy == true);
	CHECK(skipped.deletedEssCount == 0);
	CHECK(std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_1.ess"));

	// When latest save is healthy -> keep 2 newest rotating pairs + milestone + manual; delete orphan .skse.
	const auto res = SaveVault::RotateVaultSaves(dir, cfg, true);
	CHECK(res.skippedDueToUnhealthy == false);
	CHECK(res.keptCount == 2);
	CHECK(res.deletedEssCount == 2);
	CHECK(res.deletedCosaveCount == 3);  // 2 old pairs + 1 orphan

	CHECK(!std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_1.ess"));
	CHECK(!std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_1.skse"));
	CHECK(!std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_2.ess"));
	CHECK(!std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_2.skse"));
	CHECK(!std::filesystem::exists(dir / "SaveVault_Orphan_Old.skse"));

	CHECK(std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_3.ess"));
	CHECK(std::filesystem::exists(dir / "SaveVault_Hero_A_Lv1_4.ess"));
	CHECK(std::filesystem::exists(dir / "SaveVault_Hero_A_Lv2_5_MILESTONE.ess"));
	CHECK(std::filesystem::exists(dir / "ManualSave_001.ess"));

	std::filesystem::remove_all(dir, ec);
}
