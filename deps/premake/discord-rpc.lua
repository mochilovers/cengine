discord_rpc = {
	source = path.join(dependencies.basePath, "discord-rpc"),
}

function discord_rpc.import()
	links { "discord-rpc" }
	discord_rpc.includes()
end

function discord_rpc.includes()
	includedirs {
		path.join(discord_rpc.source, "include"),
	}
end

function discord_rpc.project()
	project "discord-rpc"
		language "C++"

		discord_rpc.includes()
		rapidjson.includes()

		files {
			path.join(discord_rpc.source, "src/*.h"),
			path.join(discord_rpc.source, "src/*.cpp"),
		}

		removefiles {
			path.join(discord_rpc.source, "src/dllmain.cpp"),
			path.join(discord_rpc.source, "src/*_linux.cpp"),
			path.join(discord_rpc.source, "src/*_unix.cpp"),
		}

		defines {
			"DISCORD_WINDOWS",
		}

		warnings "Off"
		kind "StaticLib"
end

table.insert(dependencies, discord_rpc)
