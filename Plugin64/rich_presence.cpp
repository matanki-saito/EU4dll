#include "pch.h"
#include "plugin_64.h"

namespace RichPresence {
	namespace {
		using SetRichPresenceFn = bool(__fastcall*)(void* steamFriends, const char* key, const char* value);

		constexpr uint8_t kVtableLoadPattern[] = {
			0x49, 0x8B, 0x04, 0x24,
			0x4C, 0x8B, 0xB8, 0x58, 0x01, 0x00, 0x00,
			0x4C, 0x8D, 0x75, 0xE0,
			0x48, 0x83, 0x7D, 0xF8, 0x10,
			0x4C, 0x0F, 0x43, 0x75, 0xE0
		};

		inline uint16_t cp1252ToUnicode(uint8_t b) noexcept {
			static constexpr uint16_t kCp1252High[32] = {
				0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
				0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
				0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
				0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
			};
			if (b >= 0x80 && b <= 0x9F) {
				return kCp1252High[b - 0x80];
			}
			return static_cast<uint16_t>(b);
		}

		inline bool appendUtf8Bmp(uint16_t cp, char* dst, size_t dstCap, size_t& outLen) noexcept {
			if (cp == 0) {
				return true;
			}
			if (cp >= 0xD800 && cp <= 0xDFFF) {
				cp = 0xFFFD;
			}
			if (cp < 0x80) {
				if (outLen + 1 >= dstCap) return false;
				dst[outLen++] = static_cast<char>(cp);
			}
			else if (cp < 0x800) {
				if (outLen + 2 >= dstCap) return false;
				dst[outLen++] = static_cast<char>(0xC0 | (cp >> 6));
				dst[outLen++] = static_cast<char>(0x80 | (cp & 0x3F));
			}
			else {
				if (outLen + 3 >= dstCap) return false;
				dst[outLen++] = static_cast<char>(0xE0 | (cp >> 12));
				dst[outLen++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
				dst[outLen++] = static_cast<char>(0x80 | (cp & 0x3F));
			}
			return true;
		}

		void decodeEscapedToUtf8(const char* src, size_t srcLen, char* dst, size_t dstCap) noexcept {
			if (dst == nullptr || dstCap == 0) {
				return;
			}
			size_t outLen = 0;
			if (src == nullptr || srcLen == 0) {
				dst[0] = '\0';
				return;
			}

			size_t i = 0;
			while (i < srcLen) {
				const uint8_t b = static_cast<uint8_t>(src[i++]);
				uint16_t cp = 0;

				if (b >= 0x10 && b <= 0x13 && (i + 2 <= srcLen)) {
					const uint8_t low = static_cast<uint8_t>(src[i++]);
					const uint8_t high = static_cast<uint8_t>(src[i++]);
					uint16_t sp = static_cast<uint16_t>((static_cast<uint16_t>(high) << 8) | low);
					switch (b) {
					case 0x10:
						break;
					case 0x11:
						sp = static_cast<uint16_t>(sp - 0x000E);
						break;
					case 0x12:
						sp = static_cast<uint16_t>(sp + 0x0900);
						break;
					case 0x13:
						sp = static_cast<uint16_t>(sp + 0x08F2);
						break;
					}
					if (sp > 0xE100 && sp < 0xEA00) {
						sp = static_cast<uint16_t>(sp - 0xE000);
					}
					cp = sp;
				}
				else {
					cp = cp1252ToUnicode(b);
				}

				if (!appendUtf8Bmp(cp, dst, dstCap, outLen)) {
					break;
				}
			}

			dst[outLen] = '\0';
		}

		bool verifySteamRichPresenceCallsite(uintptr_t address) noexcept {
			const auto* match = reinterpret_cast<const uint8_t*>(address);

			// Verify ISteamFriends::SetRichPresence vtable load (+0x158) at address - 0x5F
			if (memcmp(match - 0x5F, kVtableLoadPattern, sizeof(kVtableLoadPattern)) != 0) {
				return false;
			}

			// Verify `lea rdi, [rip+disp32] ("steam_display"); jmp +9` at address - 9
			const uint8_t* lea = match - 9;
			if (lea[0] != 0x48 || lea[1] != 0x8D || lea[2] != 0x3D || lea[7] != 0xEB || lea[8] != 0x09) {
				return false;
			}

			int32_t disp = 0;
			memcpy(&disp, lea + 3, sizeof(disp));
			const char* target = reinterpret_cast<const char*>(lea + 7 + disp);
			return memcmp(target, "steam_display", 14) == 0;
		}
	}

	extern "C" {
		void richPresenceProc1V137();

		bool __fastcall richPresenceSetHook(
			void* steamFriends,
			const char* key,
			const ParadoxTextObject* rawValue,
			SetRichPresenceFn origFn) noexcept
		{
			if (origFn == nullptr) {
				return false;
			}

			char utf8Buf[1024];
			utf8Buf[0] = '\0';

			if (rawValue != nullptr) {
				const char* src = (rawValue->len2 >= 0x10) ? rawValue->t.p : rawValue->t.text;
				const size_t srcLen = static_cast<size_t>(rawValue->len);
				if (src != nullptr && srcLen > 0 && srcLen <= 4096) {
					decodeEscapedToUtf8(src, srcLen, utf8Buf, sizeof(utf8Buf));
				}
			}

			return origFn(steamFriends, key, utf8Buf);
		}
	}

	DllError richPresenceProc1Injector(RunOptions options) {
		DllError e = {};

		switch (options.version) {
		case v1_29_0_0:
		case v1_29_1_0:
		case v1_29_2_0:
		case v1_29_3_0:
		case v1_29_4_0:
		case v1_30_1_0:
		case v1_30_2_0:
		case v1_30_3_0:
		case v1_30_4_0:
		case v1_30_5_0:
		case v1_31_1_0:
		case v1_31_2_0:
		case v1_31_3_0:
		case v1_31_4_0:
		case v1_31_5_0:
		case v1_31_6_0:
		case v1_32_0_1:
		case v1_33_0_0:
		case v1_33_3_0:
		case v1_34_2_0:
		case v1_35_1_0:
		case v1_36_0_0:
			break;
		case v1_37_0_0:
			// cmp rsi, 10h; jb +3; mov rdi, [rdi]; mov r8, r14; mov rdx, rdi; mov rcx, r12; call r15; nop
			BytePattern::temp_instance().find_pattern("48 83 FE 10 72 03 48 8B 3F 4D 8B C6 48 8B D7 49 8B CC 41 FF D7 90");
			if (BytePattern::temp_instance().count() == 1) {
				uintptr_t address = BytePattern::temp_instance().get_first().address();
				if (verifySteamRichPresenceCallsite(address)) {
					uintptr_t patchAddr = address + 9;
					uintptr_t thunkAddr = reinterpret_cast<uintptr_t>(&richPresenceProc1V137);

					// Exact 12-byte patch replacing `mov r8,r14; mov rdx,rdi; mov rcx,r12; call r15`
					// while leaving the trailing EH `nop` intact:
					//   mov rax, richPresenceProc1V137 (48 B8 <imm64>)
					//   call rax                       (FF D0)
					uint8_t patchBytes[12];
					patchBytes[0] = 0x48;
					patchBytes[1] = 0xB8;
					memcpy(patchBytes + 2, &thunkAddr, sizeof(thunkAddr));
					patchBytes[10] = 0xFF;
					patchBytes[11] = 0xD0;

					Injector::WriteMemoryRaw(patchAddr, patchBytes, sizeof(patchBytes), true);
					FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(patchAddr), sizeof(patchBytes));
					BytePattern::LoggingInfo(u8"Steam Rich Presence UTF-8変換:[OK]");
				}
				else {
					BytePattern::LoggingInfo(u8"Steam Rich Presence UTF-8変換:[SKIP]");
				}
			}
			else {
				// Non-Steam builds (GOG/Epic) may not contain this Steamworks callsite.
				BytePattern::LoggingInfo(u8"Steam Rich Presence UTF-8変換:[SKIP]");
			}
			break;
		default:
			e.richPresence.versionRichPresenceProc1Injector = true;
		}

		return e;
	}

	DllError Init(RunOptions options) {
		DllError result = {};

		result |= richPresenceProc1Injector(options);

		return result;
	}
}
