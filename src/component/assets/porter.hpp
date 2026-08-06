#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <memory>

#include "game/game.hpp"
#include <utils/memory.hpp>

namespace asset_port
{
	constexpr uint32_t nasset_magic = 'TSAN'; // "NAST" little-endian
	constexpr uint32_t nasset_version = 2;
	constexpr uint64_t name_hash_mask = 0x7FFFFFFFFFFFFFFF;

	struct nasset_header
	{
		uint32_t magic;
		uint32_t version;
		uint32_t asset_type;
		uint32_t image_size;
		uint32_t reloc_count;
		uint32_t extref_count;
		uint64_t name_hash;
	};
	static_assert(sizeof(nasset_header) == 32);

	struct nasset_extref
	{
		uint32_t image_offset;
		uint32_t asset_type;
		uint64_t name_hash;
	};
	static_assert(sizeof(nasset_extref) == 16);

	// dump-side: porters lay their asset closure into one contiguous image,
	// recording every pointer as either an internal reloc or an external ref.
	class nasset_writer
	{
	public:
		uint32_t alloc(size_t n, size_t align = 8)
		{
			const auto off = (image_.size() + (align - 1)) & ~(align - 1);
			image_.resize(off + n);
			return static_cast<uint32_t>(off);
		}

		template <typename T>
		uint32_t alloc()
		{
			return alloc(sizeof(T), alignof(T));
		}

		void write(uint32_t off, const void* src, size_t n)
		{
			std::memcpy(image_.data() + off, src, n);
		}

		template <typename T>
		void write(uint32_t off, const T& v)
		{
			write(off, &v, sizeof(T));
		}

		// pointer at image[at] targets image[target]; stored as delta, rebased on load.
		void set_internal_ptr(uint32_t at, uint32_t target)
		{
			const auto delta = static_cast<uint64_t>(target);
			write(at, delta);
			relocs_.push_back(at);
		}

		// pointer at image[at] targets another asset; resolved via name on load.
		void set_extref(uint32_t at, game::XAssetType type, uint64_t name_hash)
		{
			const uint64_t null_ptr = 0;
			write(at, null_ptr);
			extrefs_.push_back({ at, static_cast<uint32_t>(type), name_hash });
		}

		const std::string& image() const { return image_; }
		const std::vector<uint32_t>& relocs() const { return relocs_; }
		const std::vector<nasset_extref>& extrefs() const { return extrefs_; }

	private:
		std::string image_;
		std::vector<uint32_t> relocs_;
		std::vector<nasset_extref> extrefs_;
	};

	// load-side: image is already copied into the port heap and fully relocated
	// (internal ptrs rebased, extrefs resolved) before the porter sees it.
	class nasset_reader
	{
	public:
		nasset_reader(void* base, size_t size) : base_(base), size_(size) {}

		void* base() const { return base_; }
		size_t size() const { return size_; }

		template <typename T>
		T* as() const { return static_cast<T*>(base_); }

	private:
		void* base_;
		size_t size_;
	};

	struct asset_porter
	{
		virtual ~asset_porter() = default;

		virtual game::XAssetType type() const = 0;
		virtual const char* type_name() const = 0;

		virtual bool dump(uint64_t name_hash, void* header, nasset_writer& out) const = 0;

		// most assets need no post-processing; base returns the relocated image head.
		virtual void* load(nasset_reader& in, uint64_t name_hash, utils::memory::allocator& alloc) const
		{
			(void)name_hash;
			(void)alloc;
			return in.base();
		}
	};

	void register_porter(std::unique_ptr<asset_porter> porter);
	const asset_porter* porter_for_type(game::XAssetType type);
	const asset_porter* porter_for_name(const std::string& name);
	const std::vector<std::unique_ptr<asset_porter>>& porters();

	template <typename T>
	struct porter_installer
	{
		porter_installer() { register_porter(std::make_unique<T>()); }
	};
}

#define REGISTER_PORTER(name)                                 \
	namespace                                                 \
	{                                                         \
		static asset_port::porter_installer<name> __porter;   \
	}
