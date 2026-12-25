// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/BinaryParsers.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <utility>

namespace SaveVault
{
	namespace
	{
		constexpr std::string_view kEssMagic = "TESV_SAVEGAME";
		constexpr std::uint32_t    kSkseSigLE = 0x534B5345u;  // 'SKSE' little-endian (bytes "ESKS")
		constexpr std::uint32_t    kSkseSigBE = 0x45534B53u;  // 'ESKS' (bytes "SKSE")

		struct Reader
		{
			std::span<const std::uint8_t> data;
			std::size_t                   pos{ 0 };

			[[nodiscard]] bool Has(std::size_t a_count) const noexcept
			{
				return a_count <= (data.size() - pos);
			}

			template <class T>
			bool Read(T& a_out) noexcept
			{
				if (!Has(sizeof(T))) {
					return false;
				}
				std::memcpy(&a_out, data.data() + pos, sizeof(T));
				pos += sizeof(T);
				return true;
			}

			bool ReadWString(std::string& a_out)
			{
				std::uint16_t len = 0;
				if (!Read(len) || !Has(len)) {
					return false;
				}
				a_out.assign(reinterpret_cast<const char*>(data.data() + pos), len);
				pos += len;
				return true;
			}

			bool Skip(std::size_t a_count) noexcept
			{
				if (!Has(a_count)) {
					return false;
				}
				pos += a_count;
				return true;
			}
		};

		bool ReadFileBytes(const std::filesystem::path& a_path, std::vector<std::uint8_t>& a_out)
		{
			std::ifstream in(a_path, std::ios::binary | std::ios::ate);
			if (!in) {
				return false;
			}
			const auto endPos = in.tellg();
			if (endPos < 0) {
				return false;
			}
			const std::size_t size = static_cast<std::size_t>(endPos);
			a_out.resize(size);
			if (size == 0) {
				return true;
			}
			in.seekg(0, std::ios::beg);
			in.read(reinterpret_cast<char*>(a_out.data()), static_cast<std::streamsize>(size));
			return static_cast<bool>(in);
		}

		bool IsPrintableAscii(std::uint8_t a_c) noexcept
		{
			return a_c >= 0x20 && a_c <= 0x7E;
		}
	}

	std::string FormatPluginTag(std::uint32_t a_uniqueId)
	{
		const std::uint8_t b0 = static_cast<std::uint8_t>((a_uniqueId >> 24U) & 0xFFU);
		const std::uint8_t b1 = static_cast<std::uint8_t>((a_uniqueId >> 16U) & 0xFFU);
		const std::uint8_t b2 = static_cast<std::uint8_t>((a_uniqueId >> 8U) & 0xFFU);
		const std::uint8_t b3 = static_cast<std::uint8_t>(a_uniqueId & 0xFFU);

		if (IsPrintableAscii(b0) && IsPrintableAscii(b1) && IsPrintableAscii(b2) && IsPrintableAscii(b3)) {
			std::string tag;
			tag.push_back(static_cast<char>(b0));
			tag.push_back(static_cast<char>(b1));
			tag.push_back(static_cast<char>(b2));
			tag.push_back(static_cast<char>(b3));
			return tag;
		}

		char hex[16]{};
		std::snprintf(hex, sizeof(hex), "0x%08X", a_uniqueId);
		return std::string{ hex };
	}

	std::string_view LookupFriendlyPluginName(std::string_view a_tag) noexcept
	{
		static constexpr std::pair<std::string_view, std::string_view> kKnown[] = {
			{ "SKSE", "SKSE64 Core" },
			{ "SKEE", "RaceMenu / NiOverride" },
			{ "JCON", "JContainers" },
			{ "PPUT", "PapyrusUtil" },
			{ "MCMH", "MCM Helper" },
			{ "OSIM", "OStim Standalone" },
			{ "SPID", "Spell Perk Item Distributor" },
			{ "OBDY", "OBody NG" },
			{ "PO3T", "powerofthree's Tweaks" },
			{ "PO3P", "Papyrus Extender" },
			{ "IEDS", "Immersive Equipment Displays" },
			{ "PRCS", "Precision" },
			{ "TDMV", "True Directional Movement" },
			{ "THUD", "TrueHUD" },
			{ "SLAB", "SexLab" },
			{ "FISS", "FISSES" },
			{ "DYND", "DynDOLOD" },
			{ "SCAR", "SCAR" },
			{ "TNG_", "The New Gentleman" },
			{ "PHMD", "PhotoMode" },
			{ "MFIX", "MFG Fix" },
		};
		for (const auto& [tag, name] : kKnown) {
			if (tag == a_tag) {
				return name;
			}
		}
		return {};
	}

	EssParseResult ParseEssBuffer(std::span<const std::uint8_t> a_bytes)
	{
		EssParseResult out{};
		out.fileSizeBytes = a_bytes.size();

		Reader r{ a_bytes };
		if (!r.Has(kEssMagic.size())) {
			out.error = "File shorter than TESV_SAVEGAME magic";
			return out;
		}
		if (std::memcmp(r.data.data(), kEssMagic.data(), kEssMagic.size()) != 0) {
			out.error = "Invalid TESV_SAVEGAME magic header";
			return out;
		}
		r.pos += kEssMagic.size();

		std::uint32_t headerSize = 0;
		if (!r.Read(headerSize)) {
			out.error = "Truncated headerSize";
			return out;
		}
		const std::size_t headerStart = r.pos;
		if (!r.Has(headerSize)) {
			out.error = "Truncated save header";
			return out;
		}
		const std::size_t headerEnd = headerStart + headerSize;

		if (!r.Read(out.version) || !r.Read(out.saveNumber) || !r.ReadWString(out.playerName) ||
		    !r.Read(out.playerLevel) || !r.ReadWString(out.playerLocation) ||
		    !r.ReadWString(out.gameDate) || !r.ReadWString(out.playerRaceEditorId)) {
			out.error = "Truncated save header fields";
			return out;
		}

		// playerSex (u16), playerCurExp (f32), playerLvlUpExp (f32), fileTime (u64) = 18 bytes
		if (!r.Skip(18) || !r.Read(out.shotWidth) || !r.Read(out.shotHeight)) {
			out.error = "Truncated save header metadata/screenshot dimensions";
			return out;
		}

		if (out.version >= 12) {
			if (!r.Read(out.compressionType)) {
				out.error = "Truncated SSE/AE compressionType field";
				return out;
			}
		}

		if (r.pos > headerEnd) {
			out.error = "Header fields exceed declared headerSize";
			return out;
		}
		r.pos = headerEnd;

		const std::uint64_t bytesPerPixel = (out.version >= 12) ? 4ULL : 3ULL;
		out.screenshotBytes = static_cast<std::uint64_t>(out.shotWidth) *
		                      static_cast<std::uint64_t>(out.shotHeight) *
		                      bytesPerPixel;
		if (out.screenshotBytes > (r.data.size() - r.pos)) {
			out.error = "Truncated screenshot data";
			return out;
		}
		r.pos += static_cast<std::size_t>(out.screenshotBytes);

		if (out.version >= 12 && out.compressionType != 0) {
			if (!r.Read(out.uncompressedBodyBytes) || !r.Read(out.compressedBodyBytes)) {
				out.error = "Truncated compressed body length fields";
				return out;
			}
			if (out.compressedBodyBytes == 0 || !r.Has(out.compressedBodyBytes)) {
				out.error = "Truncated compressed save body";
				return out;
			}
		} else {
			if (r.pos >= r.data.size()) {
				out.error = "Missing save body payload";
				return out;
			}
			out.uncompressedBodyBytes = static_cast<std::uint32_t>(r.data.size() - r.pos);
			out.compressedBodyBytes = out.uncompressedBodyBytes;
		}

		out.valid = true;
		return out;
	}

	EssParseResult ParseEssFile(const std::filesystem::path& a_path)
	{
		std::vector<std::uint8_t> bytes;
		if (!ReadFileBytes(a_path, bytes)) {
			EssParseResult out{};
			out.error = "Failed to open or read .ess file";
			return out;
		}
		return ParseEssBuffer(bytes);
	}

	SkseCosaveParseResult ParseSkseCosaveBuffer(std::span<const std::uint8_t> a_bytes)
	{
		SkseCosaveParseResult out{};
		out.present = true;
		out.fileSizeBytes = a_bytes.size();

		if (a_bytes.empty()) {
			out.error = "Empty 0-byte .skse cosave";
			return out;
		}

		Reader        r{ a_bytes };
		std::uint32_t sig = 0;
		if (!r.Read(sig) || !r.Read(out.formatVersion) || !r.Read(out.skseVersion) ||
		    !r.Read(out.runtimeVersion) || !r.Read(out.numPlugins)) {
			out.error = "Truncated .skse cosave header";
			return out;
		}

		if (sig != kSkseSigLE && sig != kSkseSigBE) {
			out.error = "Invalid .skse cosave magic signature";
			return out;
		}

		if (out.numPlugins > 4096) {
			out.error = "Implausible plugin count in .skse cosave";
			return out;
		}

		out.plugins.reserve(out.numPlugins);
		for (std::uint32_t i = 0; i < out.numPlugins; ++i) {
			std::uint32_t uniqueId = 0;
			std::uint32_t numChunks = 0;
			std::uint32_t blockLen = 0;
			if (!r.Read(uniqueId) || !r.Read(numChunks) || !r.Read(blockLen)) {
				out.error = "Truncated plugin block header in .skse cosave";
				return out;
			}
			if (!r.Has(blockLen)) {
				out.error = "Truncated plugin block payload in .skse cosave";
				return out;
			}

			const std::size_t blockStart = r.pos;
			const std::size_t blockEnd = blockStart + blockLen;
			std::uint32_t     payloadSum = 0;

			Reader cr{ a_bytes.subspan(blockStart, blockLen), 0 };
			for (std::uint32_t c = 0; c < numChunks; ++c) {
				std::uint32_t chunkType = 0;
				std::uint32_t chunkVersion = 0;
				std::uint32_t chunkLen = 0;
				if (!cr.Read(chunkType) || !cr.Read(chunkVersion) || !cr.Read(chunkLen)) {
					out.error = "Truncated chunk header in .skse cosave";
					return out;
				}
				if (!cr.Skip(chunkLen)) {
					out.error = "Truncated chunk payload in .skse cosave";
					return out;
				}
				payloadSum += chunkLen;
			}

			if (cr.pos != blockLen) {
				out.error = "Plugin block length mismatch in .skse cosave";
				return out;
			}

			r.pos = blockEnd;

			SksePluginBlock block{};
			block.uniqueId = uniqueId;
			block.tag = FormatPluginTag(uniqueId);
			block.friendlyName = std::string{ LookupFriendlyPluginName(block.tag) };
			block.numChunks = numChunks;
			block.totalPayloadBytes = payloadSum;
			block.totalBlockBytes = 12u + blockLen;
			out.plugins.push_back(std::move(block));
		}

		out.valid = true;
		return out;
	}

	SkseCosaveParseResult ParseSkseCosaveFile(const std::filesystem::path& a_path)
	{
		std::error_code ec;
		if (!std::filesystem::exists(a_path, ec)) {
			SkseCosaveParseResult out{};
			out.present = false;
			out.valid = true;
			return out;
		}
		std::vector<std::uint8_t> bytes;
		if (!ReadFileBytes(a_path, bytes)) {
			SkseCosaveParseResult out{};
			out.present = true;
			out.valid = false;
			out.error = "Failed to open or read .skse cosave";
			return out;
		}
		return ParseSkseCosaveBuffer(bytes);
	}
}
