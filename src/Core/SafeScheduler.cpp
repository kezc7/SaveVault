// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/SafeScheduler.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace SaveVault
{
	namespace
	{
		std::string SanitizePart(std::string_view a_text, std::size_t a_maxLen)
		{
			std::string out;
			out.reserve(std::min(a_text.size(), a_maxLen));
			bool lastUnderscore = false;

			for (const char ch : a_text) {
				if (out.size() >= a_maxLen) {
					break;
				}
				const unsigned char u = static_cast<unsigned char>(ch);
				if (std::isalnum(u)) {
					out.push_back(ch);
					lastUnderscore = false;
				} else if (!lastUnderscore && !out.empty()) {
					out.push_back('_');
					lastUnderscore = true;
				}
			}

			while (!out.empty() && out.back() == '_') {
				out.pop_back();
			}
			return out;
		}
	}

	SafetyCheckResult EvaluateSafety(
		const Config&            a_config,
		const EngineSafetyState& a_state)
	{
		if (!a_state.savingAllowed) {
			return { false, "saving_disabled" };
		}
		if (a_state.saveThreadBusy) {
			return { false, "save_thread_busy" };
		}
		if (a_state.inMenu) {
			return { false, "in_menu" };
		}
		if (!a_state.isAlive) {
			return { false, "player_dead" };
		}
		if (a_state.isBleedingOut) {
			return { false, "bleedout" };
		}
		if (a_state.inCombat) {
			return { false, "in_combat" };
		}
		if (a_state.isMidair) {
			return { false, "midair" };
		}
		if (a_state.isSwimming) {
			return { false, "swimming" };
		}
		if (a_state.isRagdolled) {
			return { false, "ragdolled" };
		}
		if (a_state.isStaggered) {
			return { false, "staggered" };
		}
		if (a_state.isAttackingOrDrawing) {
			return { false, "attack_or_draw" };
		}
		if (a_state.papyrusOverstressed) {
			return { false, "papyrus_overstressed" };
		}
		if (a_state.papyrusRunningStacks > a_config.maxPapyrusRunningStacks) {
			char buf[64]{};
			std::snprintf(buf, sizeof(buf), "papyrus_stacks(%u>%u)", a_state.papyrusRunningStacks, a_config.maxPapyrusRunningStacks);
			return { false, buf };
		}
		if (a_state.papyrusWaitingMessages > a_config.maxPapyrusWaitingMessages) {
			char buf[64]{};
			std::snprintf(buf, sizeof(buf), "papyrus_queue(%u>%u)", a_state.papyrusWaitingMessages, a_config.maxPapyrusWaitingMessages);
			return { false, buf };
		}
		if (a_state.recentFrameMs > a_config.maxFrameTimeMs) {
			char buf[64]{};
			std::snprintf(buf, sizeof(buf), "frame_spike(%.1fms>%.1fms)", a_state.recentFrameMs, a_config.maxFrameTimeMs);
			return { false, buf };
		}
		return { true, {} };
	}

	std::string BuildSaveFileName(
		std::string_view a_playerName,
		std::string_view a_locationName,
		std::uint32_t    a_level,
		std::string_view a_timestamp,
		bool             a_milestone)
	{
		std::string charPart = SanitizePart(a_playerName, 20);
		if (charPart.empty()) {
			charPart = "Hero";
		}
		std::string locPart = SanitizePart(a_locationName, 24);
		if (locPart.empty()) {
			locPart = "Skyrim";
		}
		std::string tsPart = SanitizePart(a_timestamp, 20);
		if (tsPart.empty()) {
			tsPart = "00000000_000000";
		}

		std::string name = "SaveVault_";
		name += charPart;
		name += '_';
		name += locPart;
		name += "_Lv";
		name += std::to_string(a_level);
		name += '_';
		name += tsPart;
		if (a_milestone) {
			name += "_MILESTONE";
		}
		return name;
	}

	SafeScheduler::SafeScheduler(const Config& a_config) :
		config_(a_config)
	{}

	void SafeScheduler::ResetAfterLoad(std::uint32_t a_cellFormId, std::uint32_t a_playerLevel) noexcept
	{
		initialized_ = (a_cellFormId != 0 || a_playerLevel != 0);
		wasInCombat_ = false;
		lastCellFormId_ = a_cellFormId;
		lastPlayerLevel_ = a_playerLevel;
		timerElapsedSec_ = 0.0;
		postCombatElapsedSec_ = 0.0;
		awaitingPostCombat_ = false;
		cellSettleElapsedSec_ = 0.0;
		cellChangedPending_ = false;
		pendingTrigger_.reset();
		pendingIsMilestone_ = false;
	}

	void SafeScheduler::RequestManualSafeSave()
	{
		pendingTrigger_ = "manual_safe_save";
		pendingIsMilestone_ = false;
	}

	SaveCommand SafeScheduler::BuildImmediateSave(
		const EngineSafetyState& a_state,
		std::string_view         a_timestamp,
		std::string_view         a_reason)
	{
		SaveCommand cmd{};
		cmd.shouldSave = true;
		cmd.isMilestone = false;
		cmd.triggerReason = std::string{ a_reason };
		cmd.saveName = BuildSaveFileName(a_state.playerName, a_state.locationName, a_state.playerLevel, a_timestamp, false);
		return cmd;
	}

	SaveCommand SafeScheduler::Tick(
		double                   a_dtSec,
		const EngineSafetyState& a_state,
		double                   a_nowSec,
		std::string_view         a_timestamp)
	{
		SaveCommand cmd{};
		if (!config_.enabled) {
			return cmd;
		}

		if (!initialized_) {
			initialized_ = true;
			lastCellFormId_ = a_state.cellFormId;
			lastPlayerLevel_ = a_state.playerLevel;
			wasInCombat_ = a_state.inCombat;
		}

		const double dt = std::max(0.0, a_dtSec);
		timerElapsedSec_ += dt;

		// Track combat -> post-combat transition.
		if (a_state.inCombat) {
			wasInCombat_ = true;
			awaitingPostCombat_ = false;
			postCombatElapsedSec_ = 0.0;
		} else if (wasInCombat_) {
			wasInCombat_ = false;
			if (config_.saveAfterCombat) {
				awaitingPostCombat_ = true;
				postCombatElapsedSec_ = 0.0;
			}
		}

		if (awaitingPostCombat_) {
			postCombatElapsedSec_ += dt;
			if (postCombatElapsedSec_ >= config_.postCombatSettleSeconds) {
				awaitingPostCombat_ = false;
				if (!pendingTrigger_.has_value()) {
					pendingTrigger_ = "post_combat";
					pendingIsMilestone_ = false;
				}
			}
		}

		// Track level-up milestone.
		if (a_state.playerLevel > lastPlayerLevel_ && lastPlayerLevel_ > 0) {
			lastPlayerLevel_ = a_state.playerLevel;
			if (config_.saveOnLevelUp) {
				pendingTrigger_ = "level_up";
				pendingIsMilestone_ = true;
			}
		} else {
			lastPlayerLevel_ = a_state.playerLevel;
		}

		// Track cell/location change.
		if (a_state.cellFormId != 0 && a_state.cellFormId != lastCellFormId_) {
			lastCellFormId_ = a_state.cellFormId;
			if (config_.saveOnLocationChange) {
				cellChangedPending_ = true;
				cellSettleElapsedSec_ = 0.0;
			}
		}

		if (cellChangedPending_) {
			cellSettleElapsedSec_ += dt;
			if (cellSettleElapsedSec_ >= config_.cellSettleSeconds) {
				cellChangedPending_ = false;
				const double minLocSec = static_cast<double>(config_.minLocationSaveMinutes) * 60.0;
				if ((a_nowSec - lastLocationSaveSec_) >= minLocSec && !pendingTrigger_.has_value()) {
					pendingTrigger_ = "location_change";
					pendingIsMilestone_ = false;
				}
			}
		}

		// Periodic timer trigger.
		if (config_.autoSaveTimer &&
		    timerElapsedSec_ >= static_cast<double>(config_.intervalMinutes) * 60.0 &&
		    !pendingTrigger_.has_value()) {
			pendingTrigger_ = "timer";
			pendingIsMilestone_ = false;
		}

		if (!pendingTrigger_.has_value()) {
			return cmd;
		}

		const bool isManual = (*pendingTrigger_ == "manual_safe_save");
		const bool isMilestone = pendingIsMilestone_;
		if (!isManual && !isMilestone && (a_nowSec - lastAnySaveSec_) < static_cast<double>(config_.minSecondsBetweenSaves)) {
			cmd.deferredReason = "save_cooldown";
			return cmd;
		}

		const auto safety = EvaluateSafety(config_, a_state);
		if (!safety.safe) {
			cmd.deferredReason = safety.blockReason;
			return cmd;
		}

		cmd.shouldSave = true;
		cmd.isMilestone = isMilestone;
		cmd.triggerReason = *pendingTrigger_;
		cmd.saveName = BuildSaveFileName(a_state.playerName, a_state.locationName, a_state.playerLevel, a_timestamp, isMilestone);

		if (cmd.triggerReason == "location_change") {
			lastLocationSaveSec_ = a_nowSec;
		}
		lastAnySaveSec_ = a_nowSec;
		timerElapsedSec_ = 0.0;
		pendingTrigger_.reset();
		pendingIsMilestone_ = false;
		return cmd;
	}
}
