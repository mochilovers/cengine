#include <std_include.hpp>

#include "porter.hpp"

#include "game/game.hpp"

namespace asset_port
{
	namespace
	{
		struct rawfile final : asset_porter
		{
			game::XAssetType type() const override { return game::ASSET_TYPE_RAWFILE; }
			const char* type_name() const override { return "rawfile"; }

			bool dump(uint64_t name_hash, void* header, nasset_writer& out) const override
			{
				auto* rf = static_cast<game::RawFile_IW9*>(header);
				if (!rf->buffer || rf->len <= 0)
				{
					printf("[asset_port] rawfile %llx has no data\n", name_hash);
					return false;
				}

				const auto data_len = rf->compressedLen > 0
					? static_cast<size_t>(rf->compressedLen) : static_cast<size_t>(rf->len);

				const auto struct_off = out.alloc<game::RawFile_IW9>();
				const auto buffer_off = out.alloc(data_len, 1);
				out.write(buffer_off, rf->buffer, data_len);

				game::RawFile_IW9 image = *rf;
				image.name = name_hash & name_hash_mask;
				image.buffer = nullptr;
				out.write(struct_off, image);
				out.set_internal_ptr(struct_off + offsetof(game::RawFile_IW9, buffer), buffer_off);

				return true;
			}

			void* load(nasset_reader& in, uint64_t name_hash, utils::memory::allocator& alloc) const override
			{
				(void)alloc;
				auto* rf = in.as<game::RawFile_IW9>();
				rf->name = name_hash & name_hash_mask;
				return rf;
			}
		};
	}
}

//REGISTER_PORTER(asset_port::rawfile)
