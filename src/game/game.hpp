#pragma once

#include "structs.hpp"

namespace game
{
	extern uint64_t base_address;
	void load_base_address();

	DvarValue* get_current(dvar_t_IW9* dvar);
	bool dvar_is_enabled_safe(dvar_t_IW9*);

	void Dvar_SetBool_Internal(game::dvar_t* dvar, bool value);

	int Cmd_Argc();
	const char* Cmd_Argv(int argIndex);

	constexpr std::uint32_t START_DEFAULT_32 = 0x811C9DC5;
	constexpr std::uint32_t IV_DEFAULT_32 = 0x1000193;
	constexpr std::uint32_t SIGN_32 = 0x7FFFFFFF;

	constexpr std::uint64_t START_DEFAULT_64 = 0xCBF29CE484222325;
	constexpr std::uint64_t IV_DEFAULT_64 = 0x100000001B3;
	constexpr std::uint64_t IV_TYPE2_64 = 0x10000000233;
	constexpr std::uint64_t SIGN_64 = 0x7FFFFFFFFFFFFFFF;

	constexpr char validate_char(char c) {
		if (c >= 'A' && c <= 'Z') {
			return 'a' + (c - 'A');
		}
		if (c == '\\') {
			return '/';
		}
		return c;
	}

	constexpr std::uint64_t hash_64a(const std::string& str, std::uint64_t start = START_DEFAULT_64, std::uint64_t iv = IV_DEFAULT_64) {
		std::uint64_t hash = start;
		for (const char* data = str.data(); *data; data++) {
			hash = (hash ^ validate_char(*data)) * iv;
		}
		return hash;
	}

	constexpr std::uint64_t hash_64(const std::string& str, std::uint64_t start = START_DEFAULT_64, std::uint64_t iv = IV_DEFAULT_64) {
		return hash_64a(str, start, iv) & SIGN_64;
	}

	constexpr std::uint64_t IV = 0x10000000233ULL;

	constexpr std::uint64_t hash_scr_dvar(const std::string& str) 
	{
		switch (str.at(0)) {
		case 'a': case 'A': return hash_64a(str, 0xFC9B930CF7416D64, IV);
		case 'b': case 'B': return hash_64a(str, 0x9A88BEE10E2FB71C, IV);
		case 'c': case 'C': return hash_64a(str, 0x193B2D4166F1E474, IV);
		case 'd': case 'D': return hash_64a(str, 0x90BBD97D817C3BB4, IV);
		case 'e': case 'E': return hash_64a(str, 0x4BF68A19BDA2F7BC, IV);
		case 'f': case 'F': return hash_64a(str, 0x220E8473FBFE04E4, IV);
		case 'g': case 'G': return hash_64a(str, 0x85B013A4E70EDCAC, IV);
		case 'h': case 'H': return hash_64a(str, 0x35359AD030F0CECC, IV);
		case 'i': case 'I': return hash_64a(str, 0xB742F8B10AE9E1F4, IV);
		case 'j': case 'J': return hash_64a(str, 0x629C7AB30DDD511C, IV);
		case 'k': case 'K': return hash_64a(str, 0x7B50CE4016A19064, IV);
		case 'l': case 'L': return hash_64a(str, 0x827CCF83792891C4, IV);
		case 'm': case 'M': return hash_64a(str, 0xBDDB2ACB28358A7C, IV);
		case 'n': case 'N': return hash_64a(str, 0x772E559AE9E22494, IV);
		case 'o': case 'O': return hash_64a(str, 0x0F579F12D8AF33CC, IV);
		case 'p': case 'P': return hash_64a(str, 0x4EFF8082D8DFCB2C, IV);
		case 'r': case 'R': return hash_64a(str, 0x68E7F378CBD4275C, IV);
		case 's': case 'S': return hash_64a(str, 0x9EACF1B19DED9334, IV);
		case 't': case 'T': return hash_64a(str, 0xBD0C7686C08A04F4, IV);
		case 'u': case 'U': return hash_64a(str, 0x5219561CA516433C, IV);
		case 'v': case 'V': return hash_64a(str, 0xBC6AD2D970767A44, IV);
		case 'w': case 'W': return hash_64a(str, 0x8355B5EA1EC0C1CC, IV);
		case 'x': case 'X': return hash_64a(str, 0xF2C1E13850ECCEAC, IV);
		default:
			return 0;
		}
	}

	namespace iw9
	{
		constexpr std::uint64_t hash_dvar(const std::string& str)
		{
			switch (str.at(0)) {
			case 'a': case 'A': return hash_64a(str, 0xE4A68FF7D4912FD2ULL, IV);
			case 'b': case 'B': return hash_64a(str, 0x35EC9BBDCBCE1C0EULL, IV);
			case 'c': case 'C': return hash_64a(str, 0x0DA27710BE4CE51AULL, IV);
			case 'd': case 'D': return hash_64a(str, 0x7238A5E2001AEB8EULL, IV);
			case 'f': case 'F': return hash_64a(str, 0xAF25952FD142C84EULL, IV);
			case 'g': case 'G': return hash_64a(str, 0xDF9B64790A1B6DB2ULL, IV);
			case 'h': case 'H': return hash_64a(str, 0xF74A6B45EC63764EULL, IV);
			case 'l': case 'L': return hash_64a(str, 0xBFF2A0737EB2B2BEULL, IV);
			case 'm': case 'M': return hash_64a(str, 0xFBE5EB20A0DF848AULL, IV);
			case 'o': case 'O': return hash_64a(str, 0xE81A3159054FF1F2ULL, IV);
			case 'p': case 'P': return hash_64a(str, 0xA3BF3E5BFC4CB65EULL, IV);
			case 'r': case 'R': return hash_64a(str, 0x0251C962D8AB28AEULL, IV);
			case 's': case 'S': return hash_64a(str, 0x8913204B4A9FE29AULL, IV);
			case 'u': case 'U': return hash_64a(str, 0x5221A5281FDEAC5AULL, IV);
			case 'w': case 'W': return hash_64a(str, 0x62C0087A686DCC32ULL, IV);
			case 'x': case 'X': return hash_64a(str, 0x220FCCF375CE78EEULL, IV);
			case 'y': case 'Y': return hash_64a(str, 0xD368BF96F49C16B2ULL, IV);
			case 'z': case 'Z': return hash_64a(str, 0x3070CCD75C99C51EULL, IV);
			default:
				return 0;
			}
		}

		constexpr std::uint64_t hash_asset(const std::string& str) {
			return hash_64(str, 0x47F5817A5EF961BA);
		}
	}

	template <typename T>
	class symbol
	{
	public:
		symbol(const size_t address)
			: address_(reinterpret_cast<T*>(address))
		{
		}

		T* get() const
		{
			return reinterpret_cast<T*>((uint64_t)address_ + base_address);
		}

		operator T* () const
		{
			return this->get();
		}

		T* operator->() const
		{
			return this->get();
		}

	private:
		T* address_;
	};

	dvar_t_IW9* Dvar_RegisterString(const char* name, const char* str, DvarFlags flags, const char* desc);
	dvar_t_IW9* Dvar_RegisterBool(const char* dvarName, bool value, DvarFlags flags, const char* desc);
	dvar_t_IW9* Dvar_RegisterInt(const char* dvarName, int value, int min, int max, DvarFlags flags, const char* desc);
}

size_t operator"" _b(const size_t ptr);
size_t reverse_b(const size_t ptr);
size_t reverse_b(const void* ptr);

#include "symbols.hpp"
