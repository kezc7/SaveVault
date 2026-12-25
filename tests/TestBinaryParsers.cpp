// SPDX-License-Identifier: GPL-3.0-or-later
#include "SaveVault/BinaryParsers.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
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
		const auto len = static_cast<std::uint16_t>(a_s.size());
		AppendVal(a_buf, len);
		a_buf.insert(a_buf.end(), a_s.begin(), a_s.end());
	}

	std::vector<std::uint8_t> BuildValidEssV12(std::uint32_t a_compressedLen = 128)
	{
		std::vector<std::uint8_t> header;
		AppendVal<std::uint32_t>(header, 12);  // SSE/AE/VR version
		AppendVal<std::uint32_t>(header, 42);  // saveNumber
		AppendWString(header, "Dovahkiin");
		AppendVal<std::uint32_t>(header, 37);  // playerLevel
		AppendWString(header, "Whiterun");
		AppendWString(header, "012.34.56");
		AppendWString(header, "NordRace");
		AppendVal<std::uint16_t>(header, 0);     // sex
		AppendVal<float>(header, 123.0f);        // curExp
		AppendVal<float>(header, 500.0f);        // lvlUpExp
		AppendVal<std::uint64_t>(header, 99999); // fileTime
		AppendVal<std::uint32_t>(header, 4);     // shotWidth
		AppendVal<std::uint32_t>(header, 2);     // shotHeight
		AppendVal<std::uint16_t>(header, 2);     // LZ4 compression

		std::vector<std::uint8_t> buf;
		const std::string_view    magic = "TESV_SAVEGAME";
		buf.insert(buf.end(), magic.begin(), magic.end());
		AppendVal<std::uint32_t>(buf, static_cast<std::uint32_t>(header.size()));
		buf.insert(buf.end(), header.begin(), header.end());

		// RGBA screenshot: 4 * 2 * 4 = 32 bytes
		buf.resize(buf.size() + 32, 0xAA);

		// Compressed body header + payload
		AppendVal<std::uint32_t>(buf, a_compressedLen * 2);  // uncompressedLen
		AppendVal<std::uint32_t>(buf, a_compressedLen);      // compressedLen
		buf.resize(buf.size() + a_compressedLen, 0x55);
		return buf;
	}

	std::vector<std::uint8_t> BuildValidSkse(
		std::initializer_list<std::pair<std::uint32_t, std::uint32_t>> a_plugins,
		bool                                                           a_bigEndianSig = false)
	{
		std::vector<std::uint8_t> buf;
		AppendVal<std::uint32_t>(buf, a_bigEndianSig ? 0x45534B53u : 0x534B5345u);
		AppendVal<std::uint32_t>(buf, 1);         // formatVersion
		AppendVal<std::uint32_t>(buf, 0x0202060); // skseVersion
		AppendVal<std::uint32_t>(buf, 0x01064920);// runtimeVersion
		AppendVal<std::uint32_t>(buf, static_cast<std::uint32_t>(a_plugins.size()));

		for (const auto& [uid, payloadLen] : a_plugins) {
			AppendVal<std::uint32_t>(buf, uid);
			AppendVal<std::uint32_t>(buf, 1);                 // numChunks
			AppendVal<std::uint32_t>(buf, 12u + payloadLen);  // blockLen = chunk header + payload
			AppendVal<std::uint32_t>(buf, 0x54455354u);       // chunkType
			AppendVal<std::uint32_t>(buf, 1);                 // chunkVersion
			AppendVal<std::uint32_t>(buf, payloadLen);        // chunkLen
			buf.resize(buf.size() + payloadLen, 0x22);
		}
		return buf;
	}
}

TEST_CASE("ParseEssBuffer parses valid SSE/AE v12 LZ4 save and rejects corruption", "[BinaryParsers]")
{
	const auto valid = BuildValidEssV12(256);
	const auto parsed = SaveVault::ParseEssBuffer(valid);
	REQUIRE(parsed.valid);
	CHECK(parsed.version == 12);
	CHECK(parsed.saveNumber == 42);
	CHECK(parsed.playerName == "Dovahkiin");
	CHECK(parsed.playerLevel == 37);
	CHECK(parsed.playerLocation == "Whiterun");
	CHECK(parsed.playerRaceEditorId == "NordRace");
	CHECK(parsed.shotWidth == 4);
	CHECK(parsed.shotHeight == 2);
	CHECK(parsed.compressionType == 2);
	CHECK(parsed.screenshotBytes == 32);
	CHECK(parsed.compressedBodyBytes == 256);

	// Bad magic
	auto badMagic = valid;
	badMagic[0] = 'X';
	CHECK(!SaveVault::ParseEssBuffer(badMagic).valid);

	// Truncated header
	auto truncHeader = std::vector<std::uint8_t>(valid.begin(), valid.begin() + 24);
	CHECK(!SaveVault::ParseEssBuffer(truncHeader).valid);

	// Truncated screenshot
	auto truncShot = std::vector<std::uint8_t>(valid.begin(), valid.begin() + static_cast<std::ptrdiff_t>(valid.size() - 280));
	CHECK(!SaveVault::ParseEssBuffer(truncShot).valid);

	// Truncated compressed body
	auto truncBody = std::vector<std::uint8_t>(valid.begin(), valid.end() - 10);
	CHECK(!SaveVault::ParseEssBuffer(truncBody).valid);
}

TEST_CASE("ParseSkseCosaveBuffer parses LE/BE signatures, tags, and rejects corruption", "[BinaryParsers]")
{
	const auto bytes = BuildValidSkse({
		{ 0x534B4545u, 1024 },  // 'SKEE'
		{ 0x4A434F4Eu, 512 },   // 'JCON'
		{ 0x50505554u, 256 },   // 'PPUT'
		{ 0x00010203u, 64 },    // non-printable hex ID
	});

	const auto parsed = SaveVault::ParseSkseCosaveBuffer(bytes);
	REQUIRE(parsed.valid);
	REQUIRE(parsed.present);
	REQUIRE(parsed.plugins.size() == 4);

	CHECK(parsed.plugins[0].tag == "SKEE");
	CHECK(parsed.plugins[0].friendlyName == "RaceMenu / NiOverride");
	CHECK(parsed.plugins[0].totalPayloadBytes == 1024);
	CHECK(parsed.plugins[0].totalBlockBytes == 1024 + 24);
	CHECK(parsed.plugins[1].tag == "JCON");
	CHECK(parsed.plugins[1].friendlyName == "JContainers");
	CHECK(parsed.plugins[3].tag == "0x00010203");

	// Big-endian signature accepted.
	const auto beBytes = BuildValidSkse({ { 0x534B4545u, 32 } }, true);
	CHECK(SaveVault::ParseSkseCosaveBuffer(beBytes).valid);

	// 0-byte cosave rejected.
	CHECK(!SaveVault::ParseSkseCosaveBuffer({}).valid);

	// Truncated chunk payload rejected.
	auto trunc = std::vector<std::uint8_t>(bytes.begin(), bytes.end() - 8);
	CHECK(!SaveVault::ParseSkseCosaveBuffer(trunc).valid);

	// Block length mismatch rejected.
	auto badLen = BuildValidSkse({ { 0x534B4545u, 64 } });
	// Inflate blockLen by 4 bytes without matching chunk length (offset 28).
	std::uint32_t inflated = 12u + 64u + 4u;
	std::memcpy(badLen.data() + 28, &inflated, sizeof(inflated));
	badLen.resize(badLen.size() + 4, 0);
	CHECK(!SaveVault::ParseSkseCosaveBuffer(badLen).valid);
}
