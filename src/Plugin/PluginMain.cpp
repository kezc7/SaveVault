// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/Config.h"
#include "Plugin/SaveVaultRuntime.h"

#include <Windows.h>

namespace
{
	SaveVault::Config     g_config{};
	std::filesystem::path g_dataDir{};

	void ConfigAnchor() noexcept {}

	[[nodiscard]] spdlog::level::level_enum MapLogLevel(std::uint32_t a_level) noexcept
	{
		switch (a_level) {
		case 0:
			return spdlog::level::trace;
		case 1:
			return spdlog::level::debug;
		case 2:
			return spdlog::level::info;
		case 3:
			return spdlog::level::warn;
		case 4:
			return spdlog::level::err;
		default:
			return spdlog::level::info;
		}
	}

	void InitializeLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			SKSE::stl::report_and_fail("SaveVault: Failed to resolve SKSE log directory."sv);
		}
		*path /= "SaveVault.log"sv;

		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log"s, std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);

		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v"s);
		logger::info("SaveVault v1.0.0 (GPL-3.0-or-later)");
	}

	std::filesystem::path ResolvePluginDir()
	{
		HMODULE mod = nullptr;
		if (::GetModuleHandleExW(
				GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				reinterpret_cast<LPCWSTR>(&ConfigAnchor),
				&mod) &&
		    mod != nullptr) {
			std::array<wchar_t, MAX_PATH> dllPath{};
			const DWORD                   len = ::GetModuleFileNameW(mod, dllPath.data(), static_cast<DWORD>(dllPath.size()));
			if (len > 0 && len < dllPath.size()) {
				return std::filesystem::path{ dllPath.data(), dllPath.data() + len }.parent_path();
			}
		}
		return std::filesystem::path{ L"Data\\SKSE\\Plugins" };
	}

	void MessageHandler(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}

		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			SaveVault::Plugin::OnDataLoaded();
			break;
		case SKSE::MessagingInterface::kSaveGame: {
			std::string_view saveName;
			if (a_msg->data && a_msg->dataLen > 0) {
				const char* raw = static_cast<const char*>(a_msg->data);
				saveName = std::string_view{ raw, strnlen(raw, a_msg->dataLen) };
			}
			SaveVault::Plugin::OnSaveGame(saveName);
			break;
		}
		case SKSE::MessagingInterface::kPreLoadGame:
			SaveVault::Plugin::OnPreLoadGame();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
			SaveVault::Plugin::OnPostLoadGame();
			break;
		case SKSE::MessagingInterface::kNewGame:
			SaveVault::Plugin::OnNewGame();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	if (!a_skse || a_skse->IsEditor()) {
		return false;
	}

	SKSE::Init(a_skse);
	InitializeLog();

	const auto runtime = a_skse->RuntimeVersion();
	logger::info(
		"Loaded on Skyrim runtime {}.{}.{}.{} ({}).",
		runtime.major(),
		runtime.minor(),
		runtime.patch(),
		runtime.build(),
		REL::Module::IsVR() ? "VR" : (REL::Module::IsAE() ? "AE" : "SE"));

	const auto pluginDir = ResolvePluginDir();
	const auto configPath = pluginDir / L"SaveVault.ini";
	g_dataDir = pluginDir / L"SaveVault";

	if (std::filesystem::exists(configPath)) {
		g_config = SaveVault::LoadConfigFile(configPath);
		logger::info("Loaded configuration from {}", configPath.string());
	} else {
		g_config = SaveVault::Config{};
		logger::info("Configuration file not found at {}; using defaults.", configPath.string());
	}

	spdlog::set_level(MapLogLevel(g_config.logLevel));
	spdlog::flush_on(spdlog::level::warn);

	logger::info(
		"Config: enabled={} timer={}min postCombat={} locChange={} levelUp={} maxStacks={} maxQueue={} maxRotate={} verify={}",
		g_config.enabled,
		g_config.intervalMinutes,
		g_config.saveAfterCombat,
		g_config.saveOnLocationChange,
		g_config.saveOnLevelUp,
		g_config.maxPapyrusRunningStacks,
		g_config.maxPapyrusWaitingMessages,
		g_config.maxRotatingSaves,
		g_config.verifySaves);

	SaveVault::Plugin::Initialize(g_config, g_dataDir);

	if (const auto* messaging = SKSE::GetMessagingInterface()) {
		if (!messaging->RegisterListener(MessageHandler)) {
			logger::error("Failed to register SKSE messaging listener.");
			return false;
		}
	} else {
		logger::error("SKSE messaging interface unavailable.");
		return false;
	}

	return true;
}
