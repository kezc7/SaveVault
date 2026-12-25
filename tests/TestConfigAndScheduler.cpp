// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/Config.h"
#include "SaveVault/SafeScheduler.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using Catch::Approx;

TEST_CASE("SaveVault ConfigParser defaults, parsing, clamping, and missing file", "[Config]")
{
	const auto def = SaveVault::ParseConfigText("");
	CHECK(def.enabled == true);
	CHECK(def.intervalMinutes == 10);
	CHECK(def.maxPapyrusRunningStacks == 40);
	CHECK(def.maxPapyrusWaitingMessages == 150);
	CHECK(def.maxRotatingSaves == 15);
	CHECK(def.keepMilestones == true);
	CHECK(def.safeSaveKey == 0x42);

	constexpr const char* kIni = R"(
[General]
bEnabled = yes
uIntervalMinutes = 20
bSaveAfterCombat = off
fPostCombatSettleSeconds = 12.5
bSaveOnLocationChange = true
uMinLocationSaveMinutes = 8
fCellSettleSeconds = 7.0
bSaveOnLevelUp = false

[Safety]
uMaxPapyrusRunningStacks = 9999
uMaxPapyrusWaitingMessages = 1
fMaxFrameTimeMs = 500.0
uMinSecondsBetweenSaves = 5

[Vault]
uMaxRotatingSaves = 1
bDeleteOrphanCosaves = 0
bKeepMilestones = true

[Forensics]
bVerifySaves = true
fEssBloatWarnMB = 3.5
fCosaveBloatWarnMB = 1.25
fPluginJumpWarnKB = 512.0

[Hotkeys]
uSafeSaveKey = 64

[Diagnostics]
uLogLevel = 1
)";
	const auto cfg = SaveVault::ParseConfigText(kIni);
	CHECK(cfg.enabled == true);
	CHECK(cfg.intervalMinutes == 20);
	CHECK(cfg.saveAfterCombat == false);
	CHECK(cfg.postCombatSettleSeconds == Approx(12.5f));
	CHECK(cfg.minLocationSaveMinutes == 8);
	CHECK(cfg.saveOnLevelUp == false);
	CHECK(cfg.maxPapyrusRunningStacks == 500);     // clamped
	CHECK(cfg.maxPapyrusWaitingMessages == 10);    // clamped
	CHECK(cfg.maxFrameTimeMs == Approx(200.0f));   // clamped
	CHECK(cfg.minSecondsBetweenSaves == 10);       // clamped
	CHECK(cfg.maxRotatingSaves == 2);              // clamped
	CHECK(cfg.deleteOrphanCosaves == false);
	CHECK(cfg.essBloatWarnMB == Approx(3.5f));
	CHECK(cfg.cosaveBloatWarnMB == Approx(1.25f));
	CHECK(cfg.pluginJumpWarnKB == Approx(512.0f));
	CHECK(cfg.safeSaveKey == 64);
	CHECK(cfg.logLevel == 1);

	const auto missing = std::filesystem::temp_directory_path() / "savevault_nonexistent_12345.ini";
	CHECK(SaveVault::LoadConfigFile(missing).intervalMinutes == 10);
}

TEST_CASE("EvaluateSafety blocks unsafe states including Papyrus VM bursts", "[Scheduler]")
{
	SaveVault::Config            cfg{};
	SaveVault::EngineSafetyState st{};
	st.playerName = "Aria";
	st.locationName = "Riverwood";
	CHECK(SaveVault::EvaluateSafety(cfg, st).safe);

	auto bad = st;
	bad.inCombat = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "in_combat");

	bad = st;
	bad.isMidair = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "midair");

	bad = st;
	bad.isSwimming = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "swimming");

	bad = st;
	bad.inMenu = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "in_menu");

	bad = st;
	bad.saveThreadBusy = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "save_thread_busy");

	bad = st;
	bad.papyrusOverstressed = true;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason == "papyrus_overstressed");

	bad = st;
	bad.papyrusRunningStacks = 85;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason.find("papyrus_stacks") != std::string::npos);

	bad = st;
	bad.papyrusWaitingMessages = 300;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason.find("papyrus_queue") != std::string::npos);

	bad = st;
	bad.recentFrameMs = 80.0;
	CHECK(SaveVault::EvaluateSafety(cfg, bad).blockReason.find("frame_spike") != std::string::npos);
}

TEST_CASE("SafeScheduler defers during combat/Papyrus burst and supports milestones", "[Scheduler]")
{
	SaveVault::Config cfg{};
	cfg.intervalMinutes = 1;
	cfg.postCombatSettleSeconds = 2.0f;
	cfg.cellSettleSeconds = 2.0f;
	cfg.minLocationSaveMinutes = 1;
	cfg.minSecondsBetweenSaves = 10;

	SaveVault::SafeScheduler     sched{ cfg };
	SaveVault::EngineSafetyState st{};
	st.playerName = "Aela/Test:";
	st.locationName = "Whiterun * Plains";
	st.cellFormId = 0x100;
	st.playerLevel = 5;

	// Enter combat, exit combat, settle while Papyrus is still bursting -> deferred!
	st.inCombat = true;
	CHECK(!sched.Tick(1.0, st, 1.0, "20261225_120000").shouldSave);
	st.inCombat = false;
	st.papyrusRunningStacks = 90;
	auto cmd = sched.Tick(2.5, st, 3.5, "20261225_120003");
	CHECK(!cmd.shouldSave);
	CHECK(cmd.deferredReason.find("papyrus_stacks") != std::string::npos);

	// Papyrus settles -> deferred post-combat save executes automatically!
	st.papyrusRunningStacks = 5;
	cmd = sched.Tick(0.5, st, 4.0, "20261225_120004");
	REQUIRE(cmd.shouldSave);
	CHECK(cmd.triggerReason == "post_combat");
	CHECK(!cmd.isMilestone);
	CHECK(cmd.saveName.starts_with("SaveVault_Aela_Test_Whiterun_Plains_Lv5_"));

	// Level up produces a protected _MILESTONE save even during cooldown!
	st.playerLevel = 6;
	cmd = sched.Tick(0.5, st, 5.0, "20261225_120005");
	REQUIRE(cmd.shouldSave);
	CHECK(cmd.isMilestone);
	CHECK(cmd.triggerReason == "level_up");
	CHECK(cmd.saveName.ends_with("_MILESTONE"));

	// Location change after cooldown triggers save.
	st.cellFormId = 0x200;
	CHECK(!sched.Tick(1.0, st, 70.0, "20261225_120110").shouldSave);
	cmd = sched.Tick(2.5, st, 72.5, "20261225_120112");
	REQUIRE(cmd.shouldSave);
	CHECK(cmd.triggerReason == "location_change");
}
