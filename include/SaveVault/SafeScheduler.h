// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SaveVault/Config.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace SaveVault
{
	struct EngineSafetyState
	{
		bool          savingAllowed{ true };
		bool          saveThreadBusy{ false };
		bool          inMenu{ false };
		bool          inCombat{ false };
		bool          isAlive{ true };
		bool          isMidair{ false };
		bool          isSwimming{ false };
		bool          isBleedingOut{ false };
		bool          isRagdolled{ false };
		bool          isStaggered{ false };
		bool          isAttackingOrDrawing{ false };
		bool          papyrusOverstressed{ false };
		std::uint32_t papyrusRunningStacks{ 0 };
		std::uint32_t papyrusWaitingMessages{ 0 };
		double        recentFrameMs{ 16.67 };
		std::uint32_t cellFormId{ 0 };
		std::uint32_t playerLevel{ 1 };
		std::string   playerName;
		std::string   locationName;
	};

	struct SafetyCheckResult
	{
		bool        safe{ true };
		std::string blockReason;
	};

	struct SaveCommand
	{
		bool        shouldSave{ false };
		bool        isMilestone{ false };
		std::string saveName;
		std::string triggerReason;
		std::string deferredReason;
	};

	[[nodiscard]] SafetyCheckResult EvaluateSafety(
		const Config&            a_config,
		const EngineSafetyState& a_state);

	[[nodiscard]] std::string BuildSaveFileName(
		std::string_view a_playerName,
		std::string_view a_locationName,
		std::uint32_t    a_level,
		std::string_view a_timestamp,
		bool             a_milestone);

	class SafeScheduler
	{
	public:
		explicit SafeScheduler(const Config& a_config = Config{});

		void ResetAfterLoad(std::uint32_t a_cellFormId = 0, std::uint32_t a_playerLevel = 0) noexcept;
		void RequestManualSafeSave();
		[[nodiscard]] SaveCommand BuildImmediateSave(const EngineSafetyState& a_state, std::string_view a_timestamp, std::string_view a_reason);

		[[nodiscard]] SaveCommand Tick(
			double                   a_dtSec,
			const EngineSafetyState& a_state,
			double                   a_nowSec,
			std::string_view         a_timestamp);

		[[nodiscard]] bool HasPendingSave() const noexcept { return pendingTrigger_.has_value(); }

	private:
		Config config_{};

		bool          initialized_{ false };
		bool          wasInCombat_{ false };
		std::uint32_t lastCellFormId_{ 0 };
		std::uint32_t lastPlayerLevel_{ 0 };

		double timerElapsedSec_{ 0.0 };
		double postCombatElapsedSec_{ 0.0 };
		bool   awaitingPostCombat_{ false };
		double cellSettleElapsedSec_{ 0.0 };
		bool   cellChangedPending_{ false };

		double lastAnySaveSec_{ -10000.0 };
		double lastLocationSaveSec_{ -10000.0 };

		std::optional<std::string> pendingTrigger_;
		bool                       pendingIsMilestone_{ false };
	};
}
