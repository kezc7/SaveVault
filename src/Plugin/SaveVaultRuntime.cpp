// SPDX-License-Identifier: GPL-3.0-or-later
#include "Plugin/SaveVaultRuntime.h"

#include "SaveVault/ForensicsTracker.h"
#include "SaveVault/SafeScheduler.h"
#include "SaveVault/VaultRotator.h"

#include <Windows.h>

namespace SaveVault::Plugin
{
	namespace
	{
		constexpr std::uint32_t kKeyLShift = 0x2A;
		constexpr std::uint32_t kKeyRShift = 0x36;
		constexpr std::uint32_t kKeyLCtrl = 0x1D;
		constexpr std::uint32_t kKeyRCtrl = 0x9D;

		struct InspectJob
		{
			std::string saveStem;
			std::string timestampIso;
			bool        exportOnly{ false };
		};

		Config                         g_config{};
		std::filesystem::path          g_savesDir{};
		std::filesystem::path          g_historyPath{};
		std::filesystem::path          g_reportPath{};
		ForensicsTracker               g_tracker{};
		std::unique_ptr<SafeScheduler> g_scheduler{};

		// Worker thread state
		std::mutex              g_mutex;
		std::condition_variable g_cv;
		std::deque<InspectJob>  g_jobs;
		std::deque<std::string> g_alerts;
		std::atomic<bool>       g_workerRunning{ false };
		bool                    g_stopRequested{ false };
		std::thread             g_workerThread;

		// Cached summary for Ctrl+F8
		std::string g_latestSummary = "SaveVault: No saves inspected yet.";

		// Main-thread timing & input state
		LARGE_INTEGER g_qpcFreq{};
		LARGE_INTEGER g_lastQpc{};
		double        g_elapsedSec{ 0.0 };
		double        g_sampleElapsed{ 0.5 };
		double        g_emaFrameMs{ 16.67 };
		bool          g_shiftDown{ false };
		bool          g_ctrlDown{ false };
		bool          g_initialized{ false };
		bool          g_sinkRegistered{ false };

		[[nodiscard]] std::string FormatTimestampCompact()
		{
			std::time_t now = std::time(nullptr);
			std::tm     local{};
			localtime_s(&local, &now);
			char buf[32]{};
			std::snprintf(
				buf,
				sizeof(buf),
				"%04d%02d%02d_%02d%02d%02d",
				local.tm_year + 1900,
				local.tm_mon + 1,
				local.tm_mday,
				local.tm_hour,
				local.tm_min,
				local.tm_sec);
			return std::string{ buf };
		}

		[[nodiscard]] std::string FormatTimestampIso()
		{
			std::time_t now = std::time(nullptr);
			std::tm     local{};
			localtime_s(&local, &now);
			char buf[32]{};
			std::snprintf(
				buf,
				sizeof(buf),
				"%04d-%02d-%02dT%02d:%02d:%02d",
				local.tm_year + 1900,
				local.tm_mon + 1,
				local.tm_mday,
				local.tm_hour,
				local.tm_min,
				local.tm_sec);
			return std::string{ buf };
		}

		[[nodiscard]] std::filesystem::path ResolveSavesDir()
		{
			std::filesystem::path baseDir;
			if (const auto logDir = SKSE::log::log_directory()) {
				baseDir = logDir->parent_path();
			}

			std::string localSavePath = "Saves";
			if (const auto* setting = RE::GetINISetting("sLocalSavePath:General")) {
				if (setting->GetType() == RE::Setting::Type::kString) {
					if (const char* s = setting->GetString(); s && s[0] != '\0') {
						localSavePath = s;
					}
				}
			}
			while (!localSavePath.empty() && (localSavePath.back() == '\\' || localSavePath.back() == '/')) {
				localSavePath.pop_back();
			}
			if (localSavePath.empty()) {
				localSavePath = "Saves";
			}

			return baseDir / localSavePath;
		}

		[[nodiscard]] std::string NormalizeSaveStem(std::string_view a_raw)
		{
			std::filesystem::path p{ a_raw };
			return p.stem().string();
		}

		void Notify(const std::string& a_message)
		{
			if (a_message.empty()) {
				return;
			}
			logger::info("{}", a_message);
			if (g_config.showNotifications) {
				RE::DebugNotification(a_message.c_str());
			}
		}

		void PushAlert(std::string a_msg)
		{
			std::lock_guard lock{ g_mutex };
			if (g_alerts.size() >= 8) {
				g_alerts.pop_front();
			}
			g_alerts.push_back(std::move(a_msg));
		}

		[[nodiscard]] std::optional<std::string> PopAlert()
		{
			std::lock_guard lock{ g_mutex };
			if (g_alerts.empty()) {
				return std::nullopt;
			}
			std::string out = std::move(g_alerts.front());
			g_alerts.pop_front();
			return out;
		}

		[[nodiscard]] std::string FormatRecordSummary(const SaveInspectionRecord& a_rec)
		{
			char buf[256]{};
			if (a_rec.topPlugins.empty()) {
				std::snprintf(
					buf,
					sizeof(buf),
					"SaveVault: %.*s | .ess=%.2fMB | .skse=%.1fKB",
					static_cast<int>(HealthToString(a_rec.health).size()),
					HealthToString(a_rec.health).data(),
					static_cast<double>(a_rec.ess.fileSizeBytes) / (1024.0 * 1024.0),
					static_cast<double>(a_rec.cosave.fileSizeBytes) / 1024.0);
			} else {
				const auto& top = a_rec.topPlugins.front();
				std::snprintf(
					buf,
					sizeof(buf),
					"SaveVault: %.*s | .ess=%.2fMB | .skse=%.1fKB (top: %s %.1fKB)",
					static_cast<int>(HealthToString(a_rec.health).size()),
					HealthToString(a_rec.health).data(),
					static_cast<double>(a_rec.ess.fileSizeBytes) / (1024.0 * 1024.0),
					static_cast<double>(a_rec.cosave.fileSizeBytes) / 1024.0,
					top.tag.c_str(),
					static_cast<double>(top.bytes) / 1024.0);
			}
			return std::string{ buf };
		}

		void WorkerLoop()
		{
			while (true) {
				InspectJob job{};
				{
					std::unique_lock lock{ g_mutex };
					g_cv.wait(lock, []() { return g_stopRequested || !g_jobs.empty(); });
					if (g_stopRequested && g_jobs.empty()) {
						return;
					}
					job = std::move(g_jobs.front());
					g_jobs.pop_front();
				}

				if (job.exportOnly) {
					(void)g_tracker.SaveHistoryJson(g_historyPath);
					(void)g_tracker.ExportMarkdownReport(g_reportPath);
					continue;
				}

				if (job.saveStem.empty() || g_savesDir.empty()) {
					continue;
				}

				// Allow Skyrim / OS a brief window to finish flushing .ess and .skse.
				const auto essPath = g_savesDir / (job.saveStem + ".ess");
				const auto cosavePath = g_savesDir / (job.saveStem + ".skse");

				std::this_thread::sleep_for(std::chrono::milliseconds(250));
				SaveInspectionRecord rec{};
				for (int attempt = 0; attempt < 2; ++attempt) {
					rec = g_tracker.InspectAndRecord(job.saveStem, essPath, cosavePath, g_config, job.timestampIso);
					if (rec.ess.valid || attempt == 1) {
						break;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(500));
				}

				const bool isHealthy = (rec.health != SaveHealth::CorruptTruncated);
				(void)g_tracker.SaveHistoryJson(g_historyPath);
				(void)g_tracker.ExportMarkdownReport(g_reportPath);

				const auto rot = RotateVaultSaves(g_savesDir, g_config, isHealthy);
				logger::info(
					"Inspected '{}' [{}]: ess={}B ({:+}B) cosave={}B ({:+}B) | rotate: kept={} delEss={} delSkse={} skipped={}",
					rec.saveName,
					HealthToString(rec.health),
					rec.ess.fileSizeBytes,
					rec.essDeltaBytes,
					rec.cosave.fileSizeBytes,
					rec.cosaveDeltaBytes,
					rot.keptCount,
					rot.deletedEssCount,
					rot.deletedCosaveCount,
					rot.skippedDueToUnhealthy);

				const std::string summary = FormatRecordSummary(rec);
				{
					std::lock_guard lock{ g_mutex };
					g_latestSummary = summary;
				}

				if (rec.health == SaveHealth::CorruptTruncated) {
					PushAlert("SaveVault ALERT: Save '" + rec.saveName + "' failed integrity check! Rotation paused.");
				} else if (rec.health == SaveHealth::WarningBloat && !rec.warnings.empty()) {
					PushAlert("SaveVault WARNING: " + rec.warnings.front());
				}
			}
		}

		[[nodiscard]] EngineSafetyState SampleSafetyState()
		{
			EngineSafetyState st{};
			st.recentFrameMs = g_emaFrameMs;

			if (auto* ui = RE::UI::GetSingleton()) {
				st.savingAllowed = ui->IsSavingAllowed();
				st.inMenu = ui->GameIsPaused() || ui->IsMenuOpen("Loading Menu"sv) || ui->IsMenuOpen("Main Menu"sv);
			}

			if (const auto* saveMgr = RE::BGSSaveLoadManager::GetSingleton()) {
				st.saveThreadBusy = saveMgr->unk2B0.isBusy;
			}

			if (auto* player = RE::PlayerCharacter::GetSingleton()) {
				st.inCombat = player->IsInCombat();
				st.isAlive = !player->IsDead(false);
				st.isMidair = player->IsInMidair();
				st.isRagdolled = player->IsInRagdollState();
				st.playerLevel = player->GetLevel();

				if (const char* name = player->GetDisplayFullName(); name && name[0] != '\0') {
					st.playerName = name;
				}

				if (auto* cell = player->GetParentCell()) {
					st.cellFormId = cell->GetFormID();
					if (const char* loc = cell->GetFullName(); loc && loc[0] != '\0') {
						st.locationName = loc;
					} else if (const char* edid = cell->GetFormEditorID(); edid && edid[0] != '\0') {
						st.locationName = edid;
					}
				}

				if (const auto* actorState = player->AsActorState()) {
					st.isSwimming = actorState->IsSwimming();
					st.isBleedingOut = actorState->IsBleedingOut();
					st.isStaggered = static_cast<bool>(actorState->actorState2.staggered);
					const auto atk = actorState->GetAttackState();
					st.isAttackingOrDrawing = (atk != RE::ATTACK_STATE_ENUM::kNone);
				}
			}

			if (auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
				st.papyrusOverstressed = vm->overstressed;
				st.papyrusWaitingMessages = vm->uiWaitingFunctionMessages;
				RE::BSSpinLockGuard guard{ vm->runningStacksLock };
				st.papyrusRunningStacks = vm->allRunningStacks.size();
			}

			return st;
		}

		void ExecuteSaveCommand(const SaveCommand& a_cmd)
		{
			if (!a_cmd.shouldSave) {
				return;
			}
			if (auto* saveMgr = RE::BGSSaveLoadManager::GetSingleton()) {
				logger::info("Triggering safe full save '{}' (reason={}).", a_cmd.saveName, a_cmd.triggerReason);
				saveMgr->Save(a_cmd.saveName.c_str());
				if (a_cmd.isMilestone) {
					Notify("SaveVault: Saved milestone (" + a_cmd.triggerReason + ")");
				} else {
					Notify("SaveVault: Saved (" + a_cmd.triggerReason + ")");
				}
			}
		}

		class InputTicker final : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			static InputTicker* GetSingleton()
			{
				static InputTicker instance;
				return &instance;
			}

			RE::BSEventNotifyControl ProcessEvent(
				RE::InputEvent* const* a_event,
				RE::BSTEventSource<RE::InputEvent*>*) override
			{
				if (!g_config.enabled || !g_scheduler) {
					return RE::BSEventNotifyControl::kContinue;
				}

				if (a_event) {
					for (auto* ev = *a_event; ev != nullptr; ev = ev->next) {
						if (ev->GetEventType() != RE::INPUT_EVENT_TYPE::kButton ||
						    ev->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
							continue;
						}
						const auto* btn = ev->AsButtonEvent();
						if (!btn) {
							continue;
						}
						const std::uint32_t key = btn->GetIDCode();
						if (key == kKeyLShift || key == kKeyRShift) {
							g_shiftDown = btn->IsPressed();
						} else if (key == kKeyLCtrl || key == kKeyRCtrl) {
							g_ctrlDown = btn->IsPressed();
						} else if (btn->IsDown() && key == g_config.safeSaveKey) {
							if (g_shiftDown) {
								const auto st = SampleSafetyState();
								if (st.savingAllowed && !st.saveThreadBusy && !st.inMenu) {
									ExecuteSaveCommand(
										g_scheduler->BuildImmediateSave(st, FormatTimestampCompact(), "manual_force"));
								} else {
									Notify("SaveVault: Forced save blocked (menu/busy/disabled).");
								}
							} else if (g_ctrlDown) {
								{
									std::lock_guard lock{ g_mutex };
									g_jobs.push_back(InspectJob{ {}, {}, true });
								}
								g_cv.notify_one();
								std::string summary;
								{
									std::lock_guard lock{ g_mutex };
									summary = g_latestSummary;
								}
								Notify(summary);
							} else {
								g_scheduler->RequestManualSafeSave();
								Notify("SaveVault: Safe save queued (waiting for clean Papyrus state).");
							}
						}
					}
				}

				LARGE_INTEGER now{};
				::QueryPerformanceCounter(&now);
				if (g_lastQpc.QuadPart == 0 || g_qpcFreq.QuadPart == 0) {
					g_lastQpc = now;
					return RE::BSEventNotifyControl::kContinue;
				}
				const double dtSec = static_cast<double>(now.QuadPart - g_lastQpc.QuadPart) /
				                     static_cast<double>(g_qpcFreq.QuadPart);
				g_lastQpc = now;
				if (dtSec <= 0.0 || dtSec > 0.5) {
					return RE::BSEventNotifyControl::kContinue;
				}
				g_elapsedSec += dtSec;

				while (auto alert = PopAlert()) {
					Notify(*alert);
				}

				if (auto* ui = RE::UI::GetSingleton()) {
					if (ui->GameIsPaused() || ui->IsMenuOpen("Loading Menu"sv) || ui->IsMenuOpen("Main Menu"sv)) {
						return RE::BSEventNotifyControl::kContinue;
					}
				}

				const double frameMs = dtSec * 1000.0;
				if (frameMs > 0.0 && frameMs < 250.0) {
					g_emaFrameMs = g_emaFrameMs * 0.90 + frameMs * 0.10;
				}

				g_sampleElapsed += dtSec;
				if (g_sampleElapsed < 0.5) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const double stepDt = g_sampleElapsed;
				g_sampleElapsed = 0.0;

				const auto st = SampleSafetyState();
				const auto cmd = g_scheduler->Tick(stepDt, st, g_elapsedSec, FormatTimestampCompact());
				if (cmd.shouldSave) {
					ExecuteSaveCommand(cmd);
				}

				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Initialize(const Config& a_config, const std::filesystem::path& a_dataDir)
	{
		if (g_initialized) {
			return;
		}
		g_initialized = true;
		g_config = a_config;
		g_historyPath = a_dataDir / L"save_history.json";
		g_reportPath = a_dataDir / L"SaveVault_Report.md";

		::QueryPerformanceFrequency(&g_qpcFreq);
		::QueryPerformanceCounter(&g_lastQpc);

		if (g_tracker.LoadHistoryJson(g_historyPath)) {
			if (const auto* latest = g_tracker.Latest()) {
				g_latestSummary = FormatRecordSummary(*latest);
			}
			logger::info("Loaded {} previous save inspection records from {}", g_tracker.History().size(), g_historyPath.string());
		}

		g_scheduler = std::make_unique<SafeScheduler>(g_config);

		if (g_config.enabled && !g_workerRunning.load(std::memory_order_acquire)) {
			g_stopRequested = false;
			g_workerRunning.store(true, std::memory_order_release);
			g_workerThread = std::thread(WorkerLoop);
		}
	}

	void OnDataLoaded()
	{
		if (!g_config.enabled) {
			logger::info("SaveVault disabled by configuration (bEnabled=false).");
			return;
		}

		g_savesDir = ResolveSavesDir();
		logger::info("Resolved saves directory: {}", g_savesDir.string());

		if (!g_sinkRegistered) {
			if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
				input->AddEventSink(InputTicker::GetSingleton());
				g_sinkRegistered = true;
				logger::info("Registered BSInputDeviceManager safe-save ticker & hotkeys (F8=safe save, Shift+F8=force, Ctrl+F8=report).");
			} else {
				logger::warn("BSInputDeviceManager unavailable; input ticker not registered.");
			}
		}
	}

	void OnSaveGame(std::string_view a_saveName)
	{
		if (!g_config.enabled || !g_config.verifySaves || a_saveName.empty()) {
			return;
		}
		const std::string stem = NormalizeSaveStem(a_saveName);
		{
			std::lock_guard lock{ g_mutex };
			g_jobs.push_back(InspectJob{ stem, FormatTimestampIso(), false });
		}
		g_cv.notify_one();
	}

	void OnPreLoadGame()
	{
		if (g_scheduler) {
			g_scheduler->ResetAfterLoad();
		}
	}

	void OnPostLoadGame()
	{
		if (g_scheduler) {
			const auto st = SampleSafetyState();
			g_scheduler->ResetAfterLoad(st.cellFormId, st.playerLevel);
		}
		::QueryPerformanceCounter(&g_lastQpc);
		g_sampleElapsed = 0.0;
	}

	void OnNewGame()
	{
		if (g_scheduler) {
			g_scheduler->ResetAfterLoad();
		}
		::QueryPerformanceCounter(&g_lastQpc);
		g_sampleElapsed = 0.0;
	}

	void Shutdown()
	{
		{
			std::lock_guard lock{ g_mutex };
			if (!g_workerRunning.load(std::memory_order_acquire)) {
				return;
			}
			g_stopRequested = true;
		}
		g_cv.notify_all();
		if (g_workerThread.joinable()) {
			g_workerThread.join();
		}
		g_workerRunning.store(false, std::memory_order_release);
	}
}
