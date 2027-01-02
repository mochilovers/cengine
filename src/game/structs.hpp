#pragma once
//#include <d3d11.h>

#define PROTOCOL 1

#ifdef DEBUG
#define assert_sizeof(__ASSET__, __SIZE__) static_assert(sizeof(__ASSET__) == __SIZE__)
#define assert_offsetof(__ASSET__, __VARIABLE__, __OFFSET__) static_assert(offsetof(__ASSET__, __VARIABLE__) == __OFFSET__)
#else
#define assert_sizeof(__ASSET__, __SIZE__)
#define assert_offsetof(__ASSET__, __VARIABLE__, __OFFSET__)
#endif

namespace game
{
	typedef float vec_t;
	typedef vec_t vec2_t[2];
	typedef vec_t vec3_t[3];
	typedef vec_t vec4_t[4];

	enum scr_string_t : std::int32_t
	{
	};

	union DvarValue
	{
		bool enabled;
		int integer;
		unsigned int unsignedInt;
		__int64 integer64;
		unsigned __int64 unsignedInt64;
		float value;
		float vector[4];
		const char* string;
		unsigned __int8 color[4];
	};

	struct BbConstUsageFlags
	{
		bool initialized;
		DvarValue codeValue;
	};

	enum DvarType : std::uint8_t
	{
		DVAR_TYPE_BOOL = 0x0,
		DVAR_TYPE_FLOAT = 0x1,
		DVAR_TYPE_FLOAT_2 = 0x2,
		DVAR_TYPE_FLOAT_3 = 0x3,
		DVAR_TYPE_FLOAT_4 = 0x4,
		DVAR_TYPE_INT = 0x5,
		DVAR_TYPE_STRING = 0xA,
	};

	enum DvarFlags : std::uint32_t
	{
		DVAR_NOFLAG = 0,
		DVAR_ARCHIVE = 1 << 0,
		DVAR_LATCH = 1 << 1,
		DVAR_CHEAT = 1 << 2,
		DVAR_CODINFO = 1 << 3,
		DVAR_SCRIPTINFO = 1 << 4,
		DVAR_TEMP = 1 << 5,
		DVAR_SAVED = 1 << 6,
		DVAR_INTERNAL = 1 << 7,
		DVAR_EXTERNAL = 1 << 8,
		DVAR_USERINFO = 1 << 9,
		DVAR_SERVERINFO = 1 << 10,
		DVAR_ROM = 1 << 11,
		DVAR_SYSTEMINFO = 1 << 12,
		DVAR_INIT = 1 << 13,
		DVAR_FLAG_CHANGEABLE_RESET = 1 << 14,
		DVAR_FLAG_AUTOEXEC = 1 << 15,
		DVAR_UNADDABLE_FLAGS = DVAR_LATCH | DVAR_CHEAT | DVAR_EXTERNAL | DVAR_ROM | DVAR_INIT
	};

	struct dvar_t
	{
		const char* name;			// 0
		unsigned int checksum;		// 8
		char __pad[4];				// 12
		const char* description;	// 16
		unsigned int flags;			// 24
		char level[1];				// 28
		unsigned __int8 type;		// 29
		bool modified;				// 30
		char __pad2[1];				// 31
		unsigned __int16 hashNext;	// 32
		char __pad3[6];				// 34
		DvarValue current;			// 40
		DvarValue latched;			// 56
		DvarValue reset;			// 72
		char domain[0x10];			// 88
		BbConstUsageFlags BbConstUsageFlags; // 104
	}; // 128

	struct DvarLevel
	{
		char lol;
	};

	struct DvarValueBool
	{
		bool enabled;
		char pad[3];
		int hashedValue;
	};

	struct DvarValueInt
	{
		int integer;
		int hashedValue;
	};

	struct DvarValueEnum
	{
		int defaultIndex;
		int hashedValue;
	};

	struct DvarValue_
	{
		union
		{
			bool enabled;
			int integer;
			uint32_t unsignedInt;
			int64_t integer64;
			uint64_t unsignedInt64;
			float value;
			vec4_t vector;
			const char* string;
			byte color[4];
		} naked;

		uint64_t unk1;
		bool unk2;
	};
	static_assert(sizeof(DvarValue_) == 0x20);

	union DvarLimits
	{
		struct
		{
			int stringCount;
		private:
			char pad_0004[0x0004];
		public:
			const char** strings;
		} enumeration;

		struct
		{
			int min;
			int max;
		} integer;

		struct
		{
			int64_t min;
			int64_t max;
		} integer64;

		struct
		{
			uint64_t min;
			uint64_t max;
		} unsignedInt64;

		struct
		{
			float min;
			float max;
		} value;

		struct
		{
			vec_t min;
			vec_t max;
		} vector;
	};
	static_assert(sizeof(DvarLimits) == 0x10);

	struct dvar_t_ship
	{
		unsigned int checksum;
		unsigned int flags;
		DvarLevel level;
		unsigned __int8 type;
		unsigned short hashNext;
		DvarValue current;
		DvarValue latched;
		DvarValue reset;
		DvarLimits domain;
		ULONG64 padding[1];
	};

	struct dvar_t_IW9
	{
		uint64_t hash;
		uint64_t hashNext;
		unsigned int flags;
		char level[1];
		unsigned __int8 type;
		bool modified;
		DvarLimits domain;
		DvarValue current;
		DvarValue latched;
		DvarValue reset;
	};
	static_assert(sizeof(dvar_t_IW9) == 0x58);
	//static_assert(offsetof(dvar_t_ship, current) == 16);

	struct PartyData;

	struct PartyData_T10
	{
		char unknown0[0x43E0];
		int partyId;
		char unknown43E4[0x4C];
		bool areWeHost;
		bool inParty;
		bool party_systemActive;
		char unknown4433[0x7A];
		bool gameStartRequested;
	};
	static_assert(offsetof(PartyData_T10, areWeHost) == 0x4430);
	static_assert(offsetof(PartyData_T10, gameStartRequested) == 0x44AD);

	enum PartyMemberTypes : std::int32_t
	{
		PARTY_MEMBER_TYPE_ALL = 0x0,
		PARTY_MEMBER_TYPE_PLAYER_ONLY = 0x1,
		PARTY_MEMBER_TYPE_AI_ONLY = 0x2,
	};

	enum threadType
	{
		THREAD_CONTEXT_MAIN = 0x0,
		THREAD_CONTEXT_BACKEND = 0x1,
		THREAD_CONTEXT_WORKER0 = 0x2,
		THREAD_CONTEXT_WORKER1 = 0x3,
		THREAD_CONTEXT_WORKER2 = 0x4,
		THREAD_CONTEXT_WORKER3 = 0x5,
		THREAD_CONTEXT_WORKER4 = 0x6,
		THREAD_CONTEXT_WORKER5 = 0x7,
		THREAD_CONTEXT_WORKER6 = 0x8,
		THREAD_CONTEXT_WORKER7 = 0x9,
		THREAD_CONTEXT_SERVER = 0xA,
		THREAD_CONTEXT_TRACE_COUNT = 0xB,
		THREAD_CONTEXT_TRACE_LAST = 0xA,
		THREAD_CONTEXT_CINEMATIC = 0xB,
		THREAD_CONTEXT_DATABASE = 0xC,
		THREAD_CONTEXT_STREAM = 0xD,
		THREAD_CONTEXT_SNDSTREAMPACKETCALLBACK = 0xE,
		THREAD_CONTEXT_STATS_WRITE = 0xF,
		THREAD_CONTEXT_COUNT = 0x10,
	};

	enum keyCatcher_t : int
	{
		KEYCATCH_CONSOLE = 1,
	};

	enum sysEventType_t : int
	{
		SE_NONE = 0,
		SE_KEY = 1,
		SE_CHAR = 2,
	};

	enum keyNum_t : int
	{
		K_NONE = 0x0,
		K_BUTTON_A = 0x1,
		K_FIRST = 0x1,
		K_FIRSTGAMEPADBUTTON_RANGE_1 = 0x1,
		K_BUTTON_B = 0x2,
		K_BUTTON_X = 0x3,
		K_BUTTON_Y = 0x4,
		K_BUTTON_LSHLDR = 0x5,
		K_BUTTON_RSHLDR = 0x6,
		K_LASTGAMEPADBUTTON_RANGE_1 = 0x6,
		K_TAB = 0x9,
		K_ENTER = 0xD,
		K_BUTTON_START = 0xE,
		K_FIRSTGAMEPADBUTTON_RANGE_2 = 0xE,
		K_BUTTON_BACK = 0xF,
		K_BUTTON_LSTICK = 0x10,
		K_BUTTON_RSTICK = 0x11,
		K_BUTTON_LTRIG = 0x12,
		K_BUTTON_RTRIG = 0x13,
		K_DPAD_UP = 0x14,
		K_FIRSTDPAD = 0x14,
		K_DPAD_DOWN = 0x15,
		K_DPAD_LEFT = 0x16,
		K_DPAD_RIGHT = 0x17,
		K_LASTDPAD = 0x17,
		K_LASTGAMEPADBUTTON_RANGE_2 = 0x17,
		K_BUTTON_LSTICK_ALTIMAGE = 0x18,
		K_BUTTON_RSTICK_ALTIMAGE = 0x19,
		K_ESCAPE = 0x1B,
		K_APAD1_UP = 0x1C,
		K_FIRSTGAMEPADBUTTON_RANGE_3 = 0x1C,
		K_FIRSTAPAD = 0x1C,
		K_APAD1_DOWN = 0x1D,
		K_APAD1_LEFT = 0x1E,
		K_APAD1_RIGHT = 0x1F,
		K_LASTAPAD = 0x1F,
		K_LASTGAMEPADBUTTON_RANGE_3 = 0x1F,
		K_SPACE = 0x20,
		K_POUND = 0x23,
		K_APOSTROPHE = 0x27,
		K_COMMA = 0x2C,
		K_MINUS = 0x2D,
		K_PERIOD = 0x2E,
		K_SLASH = 0x2F,
		K_0 = 0x30,
		K_1 = 0x31,
		K_2 = 0x32,
		K_3 = 0x33,
		K_4 = 0x34,
		K_5 = 0x35,
		K_6 = 0x36,
		K_7 = 0x37,
		K_8 = 0x38,
		K_9 = 0x39,
		K_SEMICOLON = 0x3B,
		K_ISOB00 = 0x3C,
		K_EQUAL = 0x3D,
		K_LEFTBRACKET = 0x5B,
		K_BACKSLASH = 0x5C,
		K_RIGHTBRACKET = 0x5D,
		K_JIS_BACKSLASH = 0x5F,
		K_GRAVE = 0x60,
		K_A = 0x61,
		K_B = 0x62,
		K_C = 0x63,
		K_D = 0x64,
		K_E = 0x65,
		K_F = 0x66,
		K_G = 0x67,
		K_H = 0x68,
		K_I = 0x69,
		K_J = 0x6A,
		K_K = 0x6B,
		K_L = 0x6C,
		K_M = 0x6D,
		K_N = 0x6E,
		K_O = 0x6F,
		K_P = 0x70,
		K_Q = 0x71,
		K_R = 0x72,
		K_S = 0x73,
		K_T = 0x74,
		K_U = 0x75,
		K_V = 0x76,
		K_W = 0x77,
		K_X = 0x78,
		K_Y = 0x79,
		K_Z = 0x7A,
		K_JIS_YEN = 0x7C,
		K_TILDE = 0x7E,
		K_BACKSPACE = 0x7F,
		K_CAPSLOCK = 0x80,
		K_PRINTSCREEN = 0x81,
		K_SCROLLLOCK = 0x82,
		K_PAUSE = 0x83,
		K_UPARROW = 0x84,
		K_DOWNARROW = 0x85,
		K_LEFTARROW = 0x86,
		K_RIGHTARROW = 0x87,
		K_LALT = 0x88,
		K_RALT = 0x89,
		K_LCTRL = 0x8A,
		K_RCTRL = 0x8B,
		K_LSHIFT = 0x8C,
		K_RSHIFT = 0x8D,
		K_LWIN = 0x8E,
		K_RWIN = 0x8F,
		K_MENU = 0x90,
		K_HIRAGANA = 0x91,
		K_HENKAN = 0x92,
		K_MUHENKAN = 0x93,
		K_INS = 0x94,
		K_DEL = 0x95,
		K_PGDN = 0x96,
		K_PGUP = 0x97,
		K_HOME = 0x98,
		K_END = 0x99,
		K_F1 = 0x9A,
		K_F2 = 0x9B,
		K_F3 = 0x9C,
		K_F4 = 0x9D,
		K_F5 = 0x9E,
		K_F6 = 0x9F,
		K_F7 = 0xA0,
		K_F8 = 0xA1,
		K_F9 = 0xA2,
		K_F10 = 0xA3,
		K_F11 = 0xA4,
		K_F12 = 0xA5,
		K_F13 = 0xA6,
		K_F14 = 0xA7,
		K_F15 = 0xA8,
		K_KP_HOME = 0xA9,
		K_KP_UPARROW = 0xAA,
		K_KP_PGUP = 0xAB,
		K_KP_LEFTARROW = 0xAC,
		K_KP_NUMPAD_5 = 0xAD,
		K_KP_RIGHTARROW = 0xAE,
		K_KP_END = 0xAF,
		K_KP_DOWNARROW = 0xB0,
		K_KP_PGDN = 0xB1,
		K_KP_ENTER = 0xB2,
		K_KP_INS = 0xB3,
		K_KP_DEL = 0xB4,
		K_KP_SLASH = 0xB5,
		K_KP_MINUS = 0xB6,
		K_KP_PLUS = 0xB7,
		K_KP_NUMLOCK = 0xB8,
		K_KP_STAR = 0xB9,
		K_KP_EQUALS = 0xBA,
		K_MOUSE1 = 0xBB,
		K_START_MOUSEBUTTON = 0xBB,
		K_START_MOUSE = 0xBB,
		K_MOUSE2 = 0xBC,
		K_MOUSE3 = 0xBD,
		K_MOUSE4 = 0xBE,
		K_MOUSE5 = 0xBF,
		K_LAST_MOUSEBUTTON = 0xBF,
		K_MWHEELDOWN = 0xC0,
		K_START_MOUSEWHEEL = 0xC0,
		K_MWHEELUP = 0xC1,
		K_MWHEELLEFT = 0xC2,
		K_MWHEELRIGHT = 0xC3,
		K_LAST_MOUSEWHEEL = 0xC3,
		K_LAST_MOUSE = 0xC3,
		K_BUTTON_BACK_LTRIG = 0xC4,
		K_BUTTON_BACK_LSHLDR = 0xC5,
		K_BUTTON_BACK_RTRIG = 0xC6,
		K_BUTTON_BACK_RSHLDR = 0xC7,
		K_BUTTON_BACK_A = 0xC8,
		K_BUTTON_BACK_B = 0xC9,
		K_BUTTON_BACK_X = 0xCA,
		K_BUTTON_BACK_Y = 0xCB,
		K_BUTTON_BACK_LSTICK = 0xCC,
		K_BUTTON_BACK_RSTICK = 0xCD,
		K_BUTTON_BACK_UP = 0xCE,
		K_BUTTON_BACK_DOWN = 0xCF,
		K_BUTTON_BACK_LEFT = 0xD0,
		K_BUTTON_BACK_RIGHT = 0xD1,
		K_BUTTON_VITA_L1 = 0xD2,
		K_BUTTON_VITA_R1 = 0xD3,
		K_BUTTON_VITA_L2 = 0xD4,
		K_BUTTON_VITA_R2 = 0xD5,
		K_BUTTON_VITA_L3 = 0xD6,
		K_BUTTON_VITA_R3 = 0xD7,
		K_BUTTON_VITA_TOUCHPAD = 0xD8,
		K_BUTTON_OPTIONS = 0xD9,
		K_APAD2_UP = 0xDA,
		K_FIRSTGAMEPADBUTTON_RANGE_4 = 0xDA,
		K_FIRSTBPAD = 0xDA,
		K_APAD2_DOWN = 0xDB,
		K_APAD2_LEFT = 0xDC,
		K_APAD2_RIGHT = 0xDD,
		K_LASTBPAD = 0xDD,
		K_LASTGAMEPADBUTTON_RANGE_4 = 0xDD,
		K_INHERIT = 0xDE,
		K_LAST_KEY = 0xDE,
	};

	struct msg_t
	{
		int overflowed;
		int readOnly;
		unsigned __int8* data;
		unsigned __int8* splitData;
		int maxsize;
		int cursize;
		int splitSize;
		int readcount;
		int bit;
		int lastEntityRef;
		int targetLocalNetID;
		unsigned int compressionFlags;
	};

	struct XUID
	{
		unsigned __int64 m_id;

		void deserialize(const game::msg_t* msg);
		void serialize(const msg_t* msg);

		unsigned __int64 get_id();

		XUID* random_xuid();

		bool operator !=(const XUID* xuid);
		XUID* operator =(const XUID* xuid);
		bool operator ==(const XUID* xuid);
	};

	struct cmd_function_s
	{
		cmd_function_s* next;
		const char* name;
		const char** autoCompleteList;
		unsigned int autoCompleteListCount;
		void(__fastcall* function)();
	};

	union name_or_hash
	{
		const char* name;
		unsigned int token;
		std::uint64_t hash;
	};

	struct ScriptFile
	{
		name_or_hash raw_name; // 0
		int compressedLen; // 8
		int len; // 12
		int bytecodeLen; // 16
		char* buffer; // 24
		char* bytecode; // 32
	}; // 40

	struct ScriptFile_S4
	{
		const char* name; // 0
		char* idk; // 8
		int compressedLen; // 16
		int len; // 20
		int bytecodeLen; // 24
		char* buffer; // 32
		char* bytecode; // 40
	}; // 48

	// Load_RawFilePtr
	struct RawFile_IW9
	{
		uint64_t name; // 0
		int pad; // 8
		int compressedLen; // 12
		 __int64 len; // 16
		const char* buffer; // 24
	}; // 32

	union XAssetHeader
	{
		RawFile_IW9* rawfile;
		ScriptFile_S4* scriptfile;
	};

	struct MapInfo;

	union XAssetHeader_IW9
	{
		ScriptFile_S4* scriptfile;
		MapInfo* map_info;
	};

	/*
	enum XAssetType_pdb : std::uint32_t
	{
		ASSET_TYPE_PHYSICSLIBRARY = 0x0,
		ASSET_TYPE_PHYSICS_SFX_EVENT_ASSET = 0x1,
		ASSET_TYPE_PHYSICS_VFX_EVENT_ASSET = 0x2,
		ASSET_TYPE_PHYSICSASSET = 0x3,
		ASSET_TYPE_PHYSICS_FX_PIPELINE = 0x4,
		ASSET_TYPE_PHYSICS_FX_SHAPE = 0x5,
		ASSET_TYPE_PHYSICS_DEBUG_DATA = 0x6,
		ASSET_TYPE_XANIMPARTS = 0x7,
		ASSET_TYPE_XMODEL_SURFS = 0x8,
		ASSET_TYPE_XMODEL = 0x9,
		ASSET_TYPE_MAYHEM = 0xA,
		ASSET_TYPE_MATERIAL = 0xB,
		ASSET_TYPE_COMPUTESHADER = 0xC,
		ASSET_TYPE_SERIALIZEDSHADER = 0xD,
		ASSET_TYPE_TECHNIQUE_SET = 0xE,
		ASSET_TYPE_IMAGE = 0xF,
		ASSET_TYPE_SOUND_GLOBALS = 0x10,
		ASSET_TYPE_SOUND_BANK = 0x11,
		ASSET_TYPE_SOUND_BANK_TRANSIENT = 0x12,
		ASSET_TYPE_CLIPMAP = 0x13,
		ASSET_TYPE_COMWORLD = 0x14,
		ASSET_TYPE_GLASSWORLD = 0x15,
		ASSET_TYPE_PATHDATA = 0x16,
		ASSET_TYPE_NAVMESH = 0x17,
		ASSET_TYPE_TACGRAPH = 0x18,
		ASSET_TYPE_MAP_ENTS = 0x19,
		ASSET_TYPE_FXWORLD = 0x1A,
		ASSET_TYPE_GFXWORLD = 0x1B,
		ASSET_TYPE_GFXWORLD_TRANSIENT_ZONE = 0x1C,
		ASSET_TYPE_IESPROFILE = 0x1D,
		ASSET_TYPE_LIGHT_DEF = 0x1E,
		ASSET_TYPE_GRADING_CLUT = 0x1F,
		ASSET_TYPE_UI_MAP = 0x20,
		ASSET_TYPE_FOG_SPLINE = 0x21,
		ASSET_TYPE_ANIMCLASS = 0x22,
		ASSET_TYPE_PLAYERANIM = 0x23,
		ASSET_TYPE_GESTURE = 0x24,
		ASSET_TYPE_LOCALIZE_ENTRY = 0x25,
		ASSET_TYPE_ATTACHMENT = 0x26,
		ASSET_TYPE_WEAPON = 0x27,
		ASSET_TYPE_VFX = 0x28,
		ASSET_TYPE_IMPACT_FX = 0x29,
		ASSET_TYPE_SURFACE_FX = 0x2A,
		ASSET_TYPE_AITYPE = 0x2B,
		ASSET_TYPE_MPTYPE = 0x2C,
		ASSET_TYPE_CHARACTER = 0x2D,
		ASSET_TYPE_XMODELALIAS = 0x2E,
		ASSET_TYPE_RAWFILE = 0x2F,
		ASSET_TYPE_SCRIPTFILE = 0x30,
		ASSET_TYPE_SCRIPT_DEBUG_DATA = 0x31,
		ASSET_TYPE_STRINGTABLE = 0x32,
		ASSET_TYPE_LEADERBOARD = 0x33,
		ASSET_TYPE_VIRTUAL_LEADERBOARD = 0x34,
		ASSET_TYPE_DDL = 0x35,
		ASSET_TYPE_TRACER = 0x36,
		ASSET_TYPE_VEHICLE = 0x37,
		ASSET_TYPE_ADDON_MAP_ENTS = 0x38,
		ASSET_TYPE_NET_CONST_STRINGS = 0x39,
		ASSET_TYPE_LUA_FILE = 0x3A,
		ASSET_TYPE_SCRIPTABLE = 0x3B,
		ASSET_TYPE_EQUIPMENT_SND_TABLE = 0x3C,
		ASSET_TYPE_VECTORFIELD = 0x3D,
		ASSET_TYPE_PARTICLE_SIM_ANIMATION = 0x3E,
		ASSET_TYPE_STREAMING_INFO = 0x3F,
		ASSET_TYPE_LASER = 0x40,
		ASSET_TYPE_TTF = 0x41,
		ASSET_TYPE_SUIT = 0x42,
		ASSET_TYPE_SUITANIMPACKAGE = 0x43,
		ASSET_TYPE_CAMERA = 0x44,
		ASSET_TYPE_HUDOUTLINE = 0x45,
		ASSET_TYPE_SPACESHIPTARGET = 0x46,
		ASSET_TYPE_RUMBLE = 0x47,
		ASSET_TYPE_RUMBLE_GRAPH = 0x48,
		ASSET_TYPE_ANIM_PACKAGE = 0x49,
		ASSET_TYPE_SFX_PACKAGE = 0x4A,
		ASSET_TYPE_VFX_PACKAGE = 0x4B,
		ASSET_TYPE_FOOTSTEP_VFX = 0x4C,
		ASSET_TYPE_BEHAVIOR_TREE = 0x4D,
		ASSET_TYPE_ANIMSET = 0x4E,
		ASSET_TYPE_ASM = 0x4F,
		ASSET_TYPE_XANIM_PROCEDURALBONES = 0x50,
		ASSET_TYPE_XANIM_DYNAMICBONES = 0x51,
		ASSET_TYPE_RETICLE = 0x52,
		ASSET_TYPE_XANIMCURVE = 0x53,
		ASSET_TYPE_COVERSELECTOR = 0x54,
		ASSET_TYPE_ENEMYSELECTOR = 0x55,
		ASSET_TYPE_CLIENTCHARACTER = 0x56,
		ASSET_TYPE_CLOTHASSET = 0x57,
		ASSET_TYPE_CINEMATICMOTION = 0x58,
		ASSET_TYPE_ACCESSORY = 0x59,
		ASSET_TYPE_LOCDMGTABLE = 0x5A,
		ASSET_TYPE_BULLETPENETRATION = 0x5B,
		ASSET_TYPE_SCRIPTBUNDLE = 0x5C,
		ASSET_TYPE_BLENDSPACE2D = 0x5D,
		ASSET_TYPE_XCAM = 0x5E,
		ASSET_TYPE_CAMO = 0x5F,
		ASSET_TYPE_XCOMPOSITEMODEL = 0x60,
		ASSET_TYPE_XMODEL_DETAIL_COLLISION = 0x61,
		ASSET_TYPE_STREAM_KEY = 0x62,
		ASSET_TYPE_STREAM_TREE_OVERRIDE = 0x63,
		ASSET_TYPE_KEYVALUEPAIRS = 0x64,
		ASSET_TYPE_SUPER_TERRAIN = 0x65,
		ASSET_TYPE_NATIVE_SCRIPT_PATCH = 0x66,
		ASSET_TYPE_COLLISION_TILE = 0x67,
		ASSET_TYPE_EXECUTION = 0x68,
		ASSET_TYPE_CARRYOBJECT = 0x69,
		ASSET_TYPE_SOUNDBANKLIST = 0x6A,
		ASSET_TYPE_DECAL_VOLUME_MATERIAL = 0x6B,
		ASSET_TYPE_DECAL_VOLUME_MASK = 0x6C,
		ASSET_TYPE_DYNENTITY_LIST = 0x6D,
		ASSET_TYPE_FXWORLD_TRANSIENT_ZONE = 0x6E,
		ASSET_TYPE_DLOG_SCHEMA = 0x6F,
		ASSET_TYPE_EDGE_LIST = 0x70,
		ASSET_TYPE_COUNT = 0x71,
		ASSET_TYPE_STRING = 0x71,
		ASSET_TYPE_ASSETLIST = 0x72,
	};
	*/

	// updated for JUP, being done BY HAND
	enum XAssetType : __int32
	{
		ASSET_TYPE_PHYSICSLIBRARY,
		ASSET_TYPE_PHYSICSSFXEVENTASSET,
		ASSET_TYPE_PHYSICSVFXEVENTASSET,
		ASSET_TYPE_PHYSICSASSET,
		ASSET_TYPE_PHYSICSFXPIPELINE,
		ASSET_TYPE_PHYSICSFXSHAPE,
		ASSET_TYPE_PHYSICSDEBUGDATA,
		ASSET_TYPE_XANIM,
		ASSET_TYPE_XMODELSURFS,
		ASSET_TYPE_XMODEL,
		ASSET_TYPE_MAYHEM,
		ASSET_TYPE_MATERIAL,
		ASSET_TYPE_COMPUTESHADER,
		ASSET_TYPE_TILESHADER,
		ASSET_TYPE_LIBSHADER,
		ASSET_TYPE_VERTEXSHADER,
		ASSET_TYPE_HULLSHADER,
		ASSET_TYPE_DOMAINSHADER,
		ASSET_TYPE_PIXELSHADER,
		ASSET_TYPE_SERIALIZEDSHADER,
		ASSET_TYPE_TECHSET,
		ASSET_TYPE_IMAGE,
		ASSET_TYPE_SOUNDGLOBALVOLMOD,
		ASSET_TYPE_SOUNDGLOBALENTCHANNEL,
		ASSET_TYPE_SOUNDGLOBALCONTEXT,
		ASSET_TYPE_SOUNDGLOBALWHIZBY,
		ASSET_TYPE_SOUNDGLOBALBULLETCRACK,
		ASSET_TYPE_SOUNDGLOBALPERK,
		ASSET_TYPE_SOUNDGLOBALOCCLUSION,
		ASSET_TYPE_SOUNDGLOBALSURFACEINFO,
		ASSET_TYPE_SOUNDGLOBALCURVE,
		ASSET_TYPE_SOUNDGLOBALDOPPLER,
		ASSET_TYPE_SOUNDGLOBALSHAPECONE,
		ASSET_TYPE_SOUNDGLOBALFUTZ,
		ASSET_TYPE_SOUNDGLOBALSENDEFFECT,
		ASSET_TYPE_SOUNDGLOBALNAMETABLE,
		ASSET_TYPE_SOUNDGLOBALFACTIONTABLE,
		ASSET_TYPE_SOUNDBANK,
		ASSET_TYPE_SOUNDBANK_MERGE,
		ASSET_TYPE_SOUNDBANKTRANSIENT,
		ASSET_TYPE_COL_MAP,
		ASSET_TYPE_COM_MAP,
		ASSET_TYPE_GLASS_MAP,
		ASSET_TYPE_AIPATHS,
		ASSET_TYPE_NAVMESH,
		ASSET_TYPE_TACGRAPH,
		ASSET_TYPE_AIREGIONGRAPHS,
		ASSET_TYPE_MAP_ENTS,
		ASSET_TYPE_MAP_ENTS_TRZONE,
		ASSET_TYPE_FX_MAP,
		ASSET_TYPE_GFX_MAP,
		ASSET_TYPE_GFX_MAP_TRZONE,
		ASSET_TYPE_IESPROFILE,
		ASSET_TYPE_LIGHTDEF,
		ASSET_TYPE_GRADINGCLUT,
		ASSET_TYPE_FOGSPLINE,
		ASSET_TYPE_ANIMCLASS,
		ASSET_TYPE_PLAYERANIM,
		ASSET_TYPE_GESTURE,
		ASSET_TYPE_LOCALIZE,
		ASSET_TYPE_ATTACHMENT,
		ASSET_TYPE_WEAPON,
		ASSET_TYPE_VFX,
		ASSET_TYPE_IMPACTFX,
		ASSET_TYPE_SURFACEFX,
		ASSET_TYPE_AITYPE,
		ASSET_TYPE_CHARACTER,
		ASSET_TYPE_XMODELALIAS,
		ASSET_TYPE_RAWFILE,
		ASSET_TYPE_GSCOBJ,
		ASSET_TYPE_GSCGDB,
		ASSET_TYPE_STRINGTABLE,
		ASSET_TYPE_DDL,
		ASSET_TYPE_TRACER,
		ASSET_TYPE_VEHICLE,
		ASSET_TYPE_NETCONSTSTRINGS,
		ASSET_TYPE_LUAFILE,
		ASSET_TYPE_SCRIPTABLE,
		ASSET_TYPE_VECTORFIELD,
		ASSET_TYPE_PARTICLESIMANIMATION,
		ASSET_TYPE_STREAMINGINFO,
		ASSET_TYPE_LASER,
		ASSET_TYPE_GAMEPROPS,
		ASSET_TYPE_MATERIALSTANDARD,
		ASSET_TYPE_BEAM,
		ASSET_TYPE_TTF,
		ASSET_TYPE_SUIT,
		ASSET_TYPE_SUITANIMPACKAGE,
		ASSET_TYPE_CAMERA,
		ASSET_TYPE_HUDOUTLINE,
		ASSET_TYPE_RUMBLE,
		ASSET_TYPE_RUMBLEGRAPH,
		ASSET_TYPE_ANIMPKG,
		ASSET_TYPE_SFXPKG,
		ASSET_TYPE_VFXPKG,
		ASSET_TYPE_FOOTSTEPVFX,
		ASSET_TYPE_BEHAVIORTREE,
		ASSET_TYPE_BEHAVIORSEQUENCER,
		ASSET_TYPE_SIGHTCONFIG,
		ASSET_TYPE_SIGHTCONFIGTEMPLATE,
		ASSET_TYPE_AIANIMSET,
		ASSET_TYPE_AIASM,
		ASSET_TYPE_PROCEDURALBONES,
		ASSET_TYPE_DYNAMICBONES,
		ASSET_TYPE_PROCEDURALBLENDWEIGHTS,
		ASSET_TYPE_RETICLE,
		ASSET_TYPE_XANIMCURVE,
		ASSET_TYPE_COVERSELECTOR,
		ASSET_TYPE_ENEMYSELECTOR,
		ASSET_TYPE_CLIENTCHARACTER,
		ASSET_TYPE_CLOTHASSET,
		ASSET_TYPE_CINEMATICMOTION,
		ASSET_TYPE_ACCESSORY,
		ASSET_TYPE_LOCDMGTABLE,
		ASSET_TYPE_BULLETPENETRATION,
		ASSET_TYPE_SCRIPTBUNDLE,
		ASSET_TYPE_BLENDSPACE2D,
		ASSET_TYPE_XCAM,
		ASSET_TYPE_CAMO,
		ASSET_TYPE_XCOMPOSITEMODEL,
		ASSET_TYPE_XMODELDETAILCOLLISION,
		ASSET_TYPE_STREAMTREEOVERRIDE,
		ASSET_TYPE_KEYVALUEPAIRS,
		ASSET_TYPE_STTERRAIN,
		ASSET_TYPE_VHMDATA,
		ASSET_TYPE_VTM_SURFACEMAPSDATA,
		ASSET_TYPE_COLLISIONTILE,
		ASSET_TYPE_EXECUTION,
		ASSET_TYPE_CARRYOBJECT,
		ASSET_TYPE_SOUNDBANKLIST,
		ASSET_TYPE_WEAPONACCURACY,
		ASSET_TYPE_DECALVOLUMEMATERIAL,
		ASSET_TYPE_DECALVOLUMEMASK,
		ASSET_TYPE_DYNENTITYLIST,
		ASSET_TYPE_FX_MAP_TRZONE,
		ASSET_TYPE_VOLUMETRICHEIGHTMAP,
		ASSET_TYPE_DLOGSCHEMA,
		ASSET_TYPE_EDGELIST,
		ASSET_TYPE_STANDALONEUMBRATOME,
		ASSET_TYPE_XBONESET,
		ASSET_TYPE_RAGDOLLASSET,
		ASSET_TYPE_PHYSICSBONEGRAPH,
		ASSET_TYPE_CURVE,
		ASSET_TYPE_SKELETONCONSTRAINTS,
		ASSET_TYPE_TRIGGEREFFECT,
		ASSET_TYPE_WEAPONTRIGGER,
		ASSET_TYPE_VOLUMETRICCLOUD,
		ASSET_TYPE_CODCASTERDATA,
		ASSET_TYPE_WATERSYSTEM,
		ASSET_TYPE_WATERBUOYANCY,
		ASSET_TYPE_KEYBINDS,
		ASSET_TYPE_CALLOUTMARKERPING,
		ASSET_TYPE_LIGHTSTATE,
		ASSET_TYPE_RADIANTTELEMETRY,
		ASSET_TYPE_AIMARKUP,
		ASSET_TYPE_AIMARKUP_GENERATED,
		ASSET_TYPE_SCENARIO,
		ASSET_TYPE_AI_INTERACTION,
		ASSET_TYPE_MAPVOXELIZEDSTATEFORMAT,
		ASSET_TYPE_WATERVIS,
		ASSET_TYPE_GAMETYPE,
		ASSET_TYPE_GAMETYPETABLE,
		ASSET_TYPE_SNDMODIFIER,
		ASSET_TYPE_WEAPONBLUEPRINT,
		ASSET_TYPE_ATTACHMENTBLUEPRINT,
		ASSET_TYPE_MOVINGPLATFORM,
		ASSET_TYPE_HWCONFIG,
		ASSET_TYPE_TIMELAPSESKY,
		ASSET_TYPE_HWCONFIGURATORINFO,
		ASSET_TYPE_OBJECTIVEDATA,
		ASSET_TYPE_FONT,
		ASSET_TYPE_MOTIONMATCHINGFEATURES,
		ASSET_TYPE_MOTIONMATCHINGSET,
		ASSET_TYPE_GAMETYPESTATDATA,
		ASSET_TYPE_FONTICON,
		ASSET_TYPE_CALLOUTMARKERPINGWHEEL,
		ASSET_TYPE_HWCONFIGVAR,
		ASSET_TYPE_ZIVART,
		ASSET_TYPE_MOVIE,
		ASSET_TYPE_MAPINFO,
		ASSET_TYPE_MAPTABLE,
		ASSET_TYPE_ACHIEVEMENT,
		ASSET_TYPE_ACHIEVEMENTLIST,
		ASSET_TYPE_MATERIALDEBUGDATA,
		ASSET_TYPE_SCRIPTABLEVARIANT,
		ASSET_TYPE_LEAGUEPLAYSEASONS,
		ASSET_TYPE_SETTINGCONTEXT,
		ASSET_TYPE_AI_EVENTLIST,
		ASSET_TYPE_SOUNDEVENT,
		ASSET_TYPE_CALLOUTMARKERPINGMETADATA,
		ASSET_TYPE_PROJECT,
		ASSET_TYPE_PROJECTTABLE,
		ASSET_TYPE_GAMEMODE,
		ASSET_TYPE_SNDASSET,
		ASSET_TYPE_GFXUMBRATOME,
		ASSET_TYPE_AUDIOVISUALIZER,
		ASSET_TYPE_MATERIALANIMATIONPARAMS,
		ASSET_TYPE_NAMEPLATESETTINGS,
		ASSET_TYPE_REACTIVEAUDIOPARAMS,
		ASSET_TYPE_REACTIVEVFXPACKAGE,
		ASSET_TYPE_MATERIALSFXTABLE,
		ASSET_TYPE_FOOTSTEPSFXTABLE,
		ASSET_TYPE_REACTIVESTAGESET,
		ASSET_TYPE_FOLIAGESFXTABLE,
		ASSET_TYPE_IMPACTSFXTABLE,
		ASSET_TYPE_AIIMPACTVFXTABLE,
		ASSET_TYPE_TYPEINFO,
		ASSET_TYPE_HANDPLANTSFXTABLE,
		ASSET_TYPE_SNDTABLE,
		ASSET_TYPE_EQUIPMENTSFX,
		ASSET_TYPE_SOUNDSUBMIX,
		ASSET_TYPE_SHOCK,
		ASSET_TYPE_STORAGEFILE,
		ASSET_TYPE_ECSASSET,
		ASSET_TYPE_TRACKERFOOTSTEPFX,
		ASSET_TYPE_PLAYERSPAWNSETTINGS,
		ASSET_TYPE_PLAYERSPAWNINFLUENCER,
		ASSET_TYPE_SOUNDSPEAKERMAP,
		ASSET_TYPE_REVERBPRESET,
		ASSET_TYPE_AISHOOTSTYLESLIST,
		ASSET_TYPE_OPERATORLIST,
		ASSET_TYPE_OPERATOR,
		ASSET_TYPE_OPERATORSKIN,
		ASSET_TYPE_DISMEMBERMENT,
		ASSET_TYPE_CONVERSATION,
		ASSET_TYPE_XANIMNODE,
		ASSET_TYPE_SNDMODIFIERSET,
		ASSET_TYPE_SNDCURVE,
		ASSET_TYPE_TTLOS,
		ASSET_TYPE_MATERIALTINTANIMATIONPARAMS,
		ASSET_TYPE_MATERIALUVANIMATIONPARAMS,
		ASSET_TYPE_MATERIALCAMOANIMATIONPARAMS,
		ASSET_TYPE_MATERIALANIMATION,
		ASSET_TYPE_IMPACTFXTABLE,
		ASSET_TYPE_IMPACTTYPETOIMPACTFXTABLE,
		ASSET_TYPE_REACTIVEOPERATOR,
		ASSET_TYPE_WEATHERVOLUME,
		ASSET_TYPE_VEHICLETRICK,
		ASSET_TYPE_REACTIVEAUDIOPACKAGE,
		ASSET_TYPE_AMBIENTSFXPACKAGE,
		ASSET_TYPE_OBJECTSTOREPROJECT,
		ASSET_TYPE_OBJECTSTOREGAMEMODE,
		ASSET_TYPE_PROCEDURALBONELODSETTINGS,
		ASSET_TYPE_HWCONFIGVARGROUP,
		ASSET_TYPE_HWCONFIGTIEREDGROUP,
		ASSET_TYPE_SNDMASTERPRESET,
		ASSET_TYPE_MATERIALFLIPBOOKPARAMS,
		ASSET_TYPE_MATERIALUVDISTORTIONPARAMS,
		ASSET_TYPE_GENERICBLUEPRINT,
		ASSET_TYPE_DOWNLOADGROUPSET
	};

	enum DBMemoryType
	{
		DM_MEMORY_VIRTUAL = 0,
		DM_MEMORY_SCRIPT = 1,
		DM_MEMORY_TEMP = 2,
		DM_MEMORY_GPUTEMP = 3,
		DM_MEMORY_COUNT = 4,
	};

	enum XFileBlock
	{
		XFILE_BLOCK_SCRIPT = 6,
		XFILE_BLOCK_SCRIPT_IW9 = 8,
		MAX_XFILE_COUNT = 8,
	};

	struct XBlock
	{
		char* data;
		unsigned __int64 size;
	};

	enum Mem_PageID
	{
	};

	struct Mem_PageRange
	{
		Mem_PageID firstPageID;
		Mem_PageID lastPageID;
	};

	struct XZoneMemoryAllocation
	{
		Mem_PageRange pageRange;
		char* alloc;
		unsigned __int64 size;
	};

	struct XArchiveBlocks
	{
		XBlock blocks[MAX_XFILE_COUNT];
	};

	struct EncryptionHeader
	{
		unsigned int isEncrypted;
		char IV[16];
	};

	struct __declspec(align(8)) XFile
	{
		unsigned __int64 size;
		unsigned __int64 preloadWalkSize;
		unsigned __int64 blockSize[11];
		EncryptionHeader encryption;
	};

	struct DB_FFHeader
	{
		char magic[8]; // 0
		unsigned int headerVersion; // 8
		unsigned int xfileVersion; // 12
		bool dashCompressBuild; // 16
		bool dashEncryptBuild;
		BYTE transientFileType[1];
		unsigned int residentPartSize;
		unsigned int residentHash;
		unsigned int alwaysLoadedPartSize;
		XFile xfileHeader;
	};

	enum XAnimParameterType
	{
		INVALID = 0x0,
		BOOL_VALUE = 0x1,
		BYTE_VALUE = 0x2,
		BYTE_POINTER = 0x3,
		INT_VALUE = 0x4,
		FLOAT_VALUE = 0x5,
		FLOAT_POINTER = 0x6,
		VEC3_VALUE = 0x7,
		VEC3_POINTER = 0x8,
		STRUCT_POINTER = 0x9,
	};

	typedef XAnimParameterType FileStreamFileID;

	struct DBFileHandle
	{
		FileStreamFileID fileID;
		unsigned __int64 dcacheFileID;
	};

	struct EncryptionInfo
	{
		EncryptionHeader header;
		char privateKey[32];
	};

	struct DBFile
	{
		char name[64];
		DBFileHandle dbFileHandle;
		bool isSecured;
		EncryptionInfo encryption;
	};

	struct BDiffWindowSizes
	{
		unsigned __int64 destWindow;
		unsigned __int64 sourceWindow;
		unsigned __int64 diffWindow;
	};

	struct DB_FDHeader
	{
		char magic[8];
		unsigned int version;
		unsigned int diffVersion;
		BDiffWindowSizes residentWindowSizes;
		unsigned __int64 residentDiffCompSize;
		unsigned __int64 residentDiffUncompSize;
		DB_FFHeader baseHeader;
		DB_FFHeader newHeader;
	};

	struct DB_FFDiffData
	{
		DBFile file;
		DB_FDHeader header;
	};

	struct __declspec(align(8)) DB_FFOpenData
	{
		DBFile baseFastfile;
		DB_FFHeader baseHeader;
		DB_FFHeader topHeader;
		DB_FFDiffData diff[2];
		unsigned int diffCount;
	};

	struct XZoneTemporaryLoadData
	{
		DB_FFOpenData openData;
		XArchiveBlocks archiveBlocks;
	};

	struct XZoneMemory
	{
		XZoneMemoryAllocation alloc[DM_MEMORY_COUNT];
		XZoneTemporaryLoadData* tempData;
		// there's more data after this, be warned
	};

	enum errorParm_t
	{
		ERR_FATAL = 0x0,
		ERR_DROP = 0x1,
		ERR_SERVERDISCONNECT = 0x2,
		ERR_DISCONNECT = 0x3,
		ERR_SCRIPT = 0x4,
		ERR_SCRIPT_DROP = 0x5,
		ERR_LOCALIZATION = 0x6,
		ERR_COUNT = 0x7,
	};

	/*
	struct CmdArgs
	{
		int nesting;
		int localClientNum[8];
		int controllerIndex[8];
		int argc[8];
		const char** argv[8];
	};
	*/

	struct XZoneInfo
	{
		const char* name;
		std::uint64_t allocFlags;
		std::uint32_t unknown10;
		std::uint32_t unknown14;
	};
	static_assert(sizeof(XZoneInfo) == 0x18);

	struct XZoneInfo_T10
	{
		const char* name;
		std::uint64_t unknown08;
		std::uint64_t allocFlags;
		std::uint32_t unknown18;
		std::uint32_t unknown1C;
	};
	static_assert(sizeof(XZoneInfo_T10) == 0x20);

	enum ScriptBundleValueType_T10 : std::uint8_t
	{
		SCRIPT_BUNDLE_VALUE_STRING_T10 = 5,
		SCRIPT_BUNDLE_VALUE_OBJECT_T10 = 6,
		SCRIPT_BUNDLE_VALUE_ARRAY_T10 = 7,
		SCRIPT_BUNDLE_VALUE_LIST_T10 = 8,
		SCRIPT_BUNDLE_VALUE_UNKNOWN9_T10 = 9,
		SCRIPT_BUNDLE_VALUE_UNKNOWN10_T10 = 10,
		SCRIPT_BUNDLE_VALUE_UNKNOWN18_T10 = 18,
	};

	struct ScriptBundleString_T10
	{
		const char* value;
		std::uint64_t hash;
	};
	static_assert(sizeof(ScriptBundleString_T10) == 0x10);

	struct ScriptBundleUnknown9_T10
	{
		ScriptBundleString_T10* string;
		std::uint64_t unknown08[2];
	};
	static_assert(sizeof(ScriptBundleUnknown9_T10) == 0x18);

	struct ScriptBundleUnknown10_T10
	{
		ScriptBundleString_T10* string;
		std::uint64_t unknown08;
	};
	static_assert(sizeof(ScriptBundleUnknown10_T10) == 0x10);

	struct ScriptBundleData_T10;
	struct ScriptBundleList_T10;

	struct ScriptBundleValue_T10
	{
		ScriptBundleValueType_T10 type;
		union
		{
			std::uint64_t value;
			ScriptBundleString_T10* string;
			ScriptBundleData_T10* object;
			ScriptBundleList_T10* list;
			ScriptBundleUnknown9_T10* unknown9;
			ScriptBundleUnknown10_T10* unknown10;
		} data;
	};
	static_assert(sizeof(ScriptBundleValue_T10) == 0x10);

	struct ScriptBundleListEntry_T10
	{
		std::uint32_t* unknown00;
		ScriptBundleValue_T10* values;
		std::uint64_t* keys;
		std::uint32_t unknown00_count;
		std::uint32_t value_count;
		std::uint32_t key_count;
		std::uint32_t unknown24;
		ScriptBundleValue_T10 value;
	};
	static_assert(sizeof(ScriptBundleListEntry_T10) == 0x38);

	struct ScriptBundleListGroup_T10
	{
		std::uint64_t unknown00;
		ScriptBundleListEntry_T10* entries;
		std::uint32_t entry_count;
		std::uint32_t unknown14;
	};
	static_assert(sizeof(ScriptBundleListGroup_T10) == 0x18);

	struct ScriptBundleList_T10
	{
		ScriptBundleValue_T10* values;
		ScriptBundleListGroup_T10* groups;
		std::uint32_t value_count;
		std::uint32_t group_count;
	};
	static_assert(sizeof(ScriptBundleList_T10) == 0x18);

	struct ScriptBundleData_T10
	{
		std::uint64_t* keys;
		std::uint64_t* unknown08;
		ScriptBundleValue_T10* values;
		std::uint32_t count;
		std::uint32_t unknown1C;
	};
	static_assert(sizeof(ScriptBundleData_T10) == 0x20);

	struct MapInfo
	{
		std::uint64_t name;
		const char* map_name;
	};
	static_assert(sizeof(MapInfo) == 0x10);

	struct MapInfo_T10 : MapInfo
	{
		const char* strings10[5]; // game types, script folder, script path, const baselines, loading image
		void* image;
		const char* preview_image;
		const char* unknown48;
		char unknown50[0x40];
		std::uint64_t unknown90;
		void* unknown98;
		std::uint64_t unknownA0;
		void* unknownA8;
		ScriptBundleData_T10 data;
	};
	static_assert(sizeof(MapInfo_T10) == 0xD0);

	struct MapTable
	{
		std::uint64_t name;
		std::uint32_t map_count;
		std::uint32_t unknown0C;
		MapInfo** maps;
	};
	static_assert(sizeof(MapTable) == 0x18);

	struct CmdArgs
	{
		int nesting;
		int localClientNum[8];
		int controllerIndex[8];
		int argc[8];
		const char** argv[8];
		char textPool[16384]; // new all below and here
		const char* argvPool[512];
		int usedTextPool[8];
		int totalUsedArgvPool;
		int totalUsedTextPool;
	};

	struct SvCommandInfo
	{
		const char* name;
		void(__fastcall* function)();
		cmd_function_s svvar;
	};

	enum SvClientConnectionState : std::uint8_t
	{
		CS_FREE = 0,
		CS_ZOMBIE = 1,
	};

	struct SvClient
	{
		void* __vftable; // 0
		SvClientConnectionState state; // 8
	};
	assert_offsetof(SvClient, state, 8);

	struct gentity_s
	{
		__int16 s_number; // 0
		char __pad0[0x8E]; // 2
		__int16 client_num; // 144
		//char __pad1[0x8E];// 146
	};

	struct scr_entref_t
	{
		unsigned short entnum;
		unsigned short classnum;
	};

	struct scrContext_t;

	using builtin_function = void(*)(scrContext_t*);
	using builtin_method = void(*)(scrContext_t*, scr_entref_t);

	// one entry of a ScrAPI builtin collection; the engine keeps the pointer, so defs must outlive registration
	struct BuiltinDef
	{
		std::uint64_t name;   // HashJupScr of the GSC identifier
		const void* handler;  // builtin_function or builtin_method
		bool dev_only;        // devblock required
		std::uint8_t min_params; // SAT refuses to link a call outside the range, JUP and T10 ignore it
		std::uint8_t max_params;
	};
	static_assert(sizeof(BuiltinDef) == 24);

	struct BuiltinTable
	{
		const BuiltinDef* defs;
		std::uint64_t count;
	};
	static_assert(sizeof(BuiltinTable) == 16);

	struct ScriptCodePos
	{
		const char* m_scriptPos;
	};

	struct VariableStackBuffer
	{
		const char* pos;
		unsigned __int16 size;
		unsigned __int16 bufLen;
		unsigned __int16 localId; // type unsigned int?
		char time;
		char buf[1];
	};

	union VariableUnion
	{
		int intValue;
		unsigned int uintValue;
		float floatValue;
		unsigned int stringValue;
		const float* vectorValue;
		const char* codePosValue;
		unsigned __int64 scriptCodePosValue;
		unsigned __int64 hashValue;
		unsigned int pointerValue;
		VariableStackBuffer* stackValue;
		unsigned int entityOffset;
	};

	struct VariableValue
	{
		VariableUnion u; // 0
		int type; // 8
	};

	enum VariableType
	{
		VAR_UNDEFINED = 0x0,
		VAR_BEGIN_REF = 0x1,
		VAR_POINTER = 0x1,
		VAR_STRING = 0x2,
		VAR_ISTRING = 0x3,
		VAR_VECTOR = 0x4,
		VAR_END_REF = 0x5,
		VAR_FLOAT = 0x5,
		VAR_INTEGER = 0x6,
		VAR_CODEPOS = 0x7,
		VAR_PRECODEPOS = 0x8,
		VAR_FUNCTION = 0x9,
		VAR_BUILTIN_FUNCTION = 0xA,
		VAR_BUILTIN_METHOD = 0xB,
		VAR_STACK = 0xC,
		VAR_ANIMATION = 0xD,
		//VAR_DEVELOPER_CODEPOS = 0xE,
		VAR_PRE_ANIMATION = 0xE,
		VAR_ANIM_TREE = 0xF,
		VAR_THREAD = 0x10,
		VAR_NOTIFY_THREAD = 0x11,
		VAR_TIME_THREAD = 0x12,
		VAR_CHILD_THREAD = 0x13,
		VAR_OBJECT = 0x14,
		VAR_DEAD_ENTITY = 0x15,
		VAR_ENTITY = 0x16,
		VAR_ARRAY = 0x17,
		VAR_DEAD_THREAD = 0x18,
		VAR_COUNT = 0x19,
		VAR_FREE = 0x19,
		VAR_THREAD_LIST = 0x1A,
		VAR_ENDON_LIST = 0x1B,
		VAR_TOTAL_COUNT = 0x1C,

		// idk what these are, but i'll keep them
		VAR_FIRST_OBJECT = 0x11,
		VAR_FIRST_CLEARABLE_OBJECT = 0x15,
		VAR_LAST_NONENTITY_OBJECT = 0x15,
		VAR_FIRST_ENTITY_OBJECT = 0x17,
		VAR_FIRST_NONFIELD_OBJECT = 0x18,
		VAR_FIRST_DEAD_OBJECT = 0x19,
	};

	struct ObjectVariableChildren
	{
		unsigned __int16 firstChild;
		unsigned __int16 lastChild;
	};

	struct ObjectVariableValue_u_f
	{
		unsigned __int16 prev;
		unsigned __int16 next;
	};

	union ObjectVariableValue_u_o_u
	{
		unsigned __int16 size;
		unsigned __int16 entnum;
		unsigned __int16 nextEntId;
		unsigned __int16 self;
	};

	struct	ObjectVariableValue_u_o
	{
		unsigned __int16 refCount;
		ObjectVariableValue_u_o_u u;
	};

	union ObjectVariableValue_w
	{
		unsigned int type;
		unsigned int classnum;
		unsigned int notifyName;
		unsigned int waitTime;
		unsigned int parentLocalId;
	};

	union ObjectVariableValue_u
	{
		ObjectVariableValue_u_f f;
		ObjectVariableValue_u_o o;
	};

	struct ObjectVariableValue
	{
		ObjectVariableValue_u u;
		ObjectVariableValue_w w;
	};

	/* 21481 */
	struct ChildVariableValue_FreeListOrVariableUnion_f
	{
		unsigned int prev;
		unsigned int next;
	};

	/* 21482 */
	union ChildVariableValue_FreeListOrVariableUnion
	{
		ChildVariableValue_FreeListOrVariableUnion_f f;
		VariableUnion u;
	};

	struct ChildBucketMatchKeys_keys
	{
		unsigned __int16 name_hi;
		unsigned __int16 parentId;
	};

	/* 21485 */
	union ChildBucketMatchKeys
	{
		ChildBucketMatchKeys_keys keys;
		unsigned int match;
	};

	struct ChildVariableValue
	{
		ChildVariableValue_FreeListOrVariableUnion u;
		unsigned int next;
		char type;
		char name_lo;
		ChildBucketMatchKeys k;
		unsigned int nextSibling;
		unsigned int prevSibling;
	};

	struct function_stack_t
	{
		ScriptCodePos pos; // 0
		unsigned int localId; // 8
		unsigned int localVarCount; // 12
		VariableValue* top; // 16
		VariableValue* startTop; // 24
	};

	struct __declspec(align(8)) function_frame_t
	{
		function_stack_t fs;
		BYTE topType[1];
	};

	struct scrContext_t
	{
		char __pad0[3184]; // 0
		bool script_loading; // 3184
		unsigned int m_funcBegin; // 3188
		unsigned int m_funcEnd; // 3192
		unsigned int m_funcCount; // 3196
		unsigned int m_methBegin; // 3200
		unsigned int m_methEnd; // 3204
		unsigned int m_methCount; // 3208
		unsigned int unk_pad; // 3212
		builtin_function* m_pFuncTable; // 3216
		builtin_method* m_pMethTable; // 3224
		char __pad3[10248]; // 3232

		ObjectVariableValue* objectVariableValue; // 13480
		ObjectVariableChildren* objectVariableChildren; // 13488
		void* unk_0; // 13496
		ChildVariableValue* childVariableValue; // 13504

		function_stack_t m_fs;	// 13512 (a)
		char __pad3_1[33984];	// 13544
		//int m_errorLevel;		// 31088
		//int startTime;		// 31108

		unsigned int* localVars; // 47528
		VariableValue* maxstack; // 47536 (scrVmPub_t->maxstack)
		int function_count; // 47544
		int __pad4; // 47548
		function_frame_t* function_frame; // 47552
		VariableValue* top; // 47560
		int __pad5; // 47568

		// confirmed all below
		unsigned int inparamcount; // 47572
		unsigned int outparamcount; // 47576
		unsigned int breakpointOutparamcount; // 47580 (PDB says this)
		function_frame_t function_frame_start[64]; // 47584
		char __pad6[32776]; // 50144

		function_stack_t m_fs_real; // 82920
		int m_threadCount;
	};
	static_assert(offsetof(scrContext_t, m_funcBegin) == 3188);
	static_assert(offsetof(scrContext_t, function_count) == 47544);
	static_assert(offsetof(scrContext_t, outparamcount) == 47576);
	static_assert(offsetof(scrContext_t, m_fs_real) == 82920);
	static_assert(offsetof(scrContext_t, m_threadCount) == 82952);

	/*
		
		zone research
	
	*/
	struct WeaponAnimPackage
	{
		const char* name; // 0
		char __pad0[56]; // 8
	};
	static_assert(sizeof(WeaponAnimPackage) == 64);

	struct WeaponDef
	{
		const char* szOverlayName; // 0
		char __pad0[112]; // 8

		// new to 1.20
		void* playerShadowModel; // 120
		void* playerShadowModelLeftHand; // 128
		void* playerShadowModelRightHand; // 136

		WeaponAnimPackage* szXAnims; // 144
		WeaponAnimPackage* szXAnimsRightHanded; // 152
		WeaponAnimPackage* szXAnimsLeftHanded; // 160

		char __pad1[5128]; // 168
	};
	static_assert(sizeof(WeaponDef) == 5296);

	struct GfxWrappedBuffer
	{
		void* buffer; // 0
		char view[48]; // 8
		void* data; // 56
	};
	static_assert(sizeof(GfxWrappedBuffer) == 64);

	struct GfxFrustumLights
	{
		char __pad0[64]; // 0
		GfxWrappedBuffer indexBuffer;		// 64
		GfxWrappedBuffer vertexBuffer;		// 128
	};
	static_assert(sizeof(GfxFrustumLights) == 192);

	struct GfxWorld
	{
		const char* name; // 0
		const char* baseName; // 8
		int bspVersion; // 16

		char __pad0[14460]; // 20
		char dynamicLightset[928]; // 14480
		char mayhemSelfVis[112]; // 15408

		GfxFrustumLights frustumLights; // 15520 (160 on 1.19, 32 byte difference)

		// this can all be stored into the pad but im using it for debugging
		void* lightViewFrustums; // 15712
		void* primaryLights; // 15720
		__int64 voxelTreeCount; // 15728
		void* voxelTree; // 15736

		char __pad1[2064]; // 15744
	};
	static_assert(sizeof(GfxWorld) == 17808);

	namespace iw8_1_19
	{
		struct WeaponDef
		{
			const char* szOverlayName; // 0
			char __pad0[112]; // 8

			WeaponAnimPackage* szXAnims; // 120
			WeaponAnimPackage* szXAnimsRightHanded; // 128
			WeaponAnimPackage* szXAnimsLeftHanded; // 136

			char __pad1[5128]; // 144
		};
		static_assert(sizeof(iw8_1_19::WeaponDef) == 5272);

		struct GfxWrappedBuffer
		{
			void* buffer; // 0
			char __pad0[24]; // 8
		};

		struct GfxFrustumLights
		{
			char __pad0[64]; // 0
			iw8_1_19::GfxWrappedBuffer indexBuffer; // 64
			game::GfxWrappedBuffer vertexBuffer; // 96
		};
		static_assert(sizeof(iw8_1_19::GfxFrustumLights) == 160);

		struct GfxWorld
		{
			const char* name; // 0
			const char* baseName; // 8
			int bspVersion; // 16

			char __pad0[14460]; // 20
			char dynamicLightset[928]; // 14480

			// this can all be stored into the pad but im using it for debugging
			char mayhemSelfVis[112]; // 15408
			iw8_1_19::GfxFrustumLights frustumLights; // 15520
			void* lightViewFrustums; // 15680
			void* primaryLights; // 15688
			__int64 voxelTreeCount; // 15696
			void* voxelTree; // 15704

			char __pad1[2064]; // 15712
		};
		static_assert(sizeof(iw8_1_19::GfxWorld) == 17776);
	}

#pragma warning(push)
#pragma warning(disable: 4324)
	struct __declspec(align(8)) GameStateInfo
	{
		bool usingRecipe;
	};
#pragma warning(pop)

	enum GameModeType : std::uint32_t
	{
		GAME_MODE_NONE = 0x0,
		GAME_MODE_SP = 0x1,
		GAME_MODE_MP = 0x2,
		GAME_MODE_CP = 0x3,
	};

	struct GfxFont
	{
		const char* name;
		int height;
		int ttf_count;
		void* ttf_defs[4];
	};

	struct FontGlowStyle
	{
		float glow_min_distance_;			// 0x0000
		float glow_max_distance_;			// 0x0004
		vec2_t glow_uv_offset_;				// 0x0008
		vec4_t glow_color_;					// 0x0010
		float outline_glow_min_distance_;	// 0x0020
		float outline_glow_max_distance_;	// 0x0024
		vec4_t outline_glow_color_;			// 0x0028
	};

	// =========================================================================
	// Weapon (0x3C / 60 bytes)
	// =========================================================================
	struct Weapon
	{
		unsigned __int16 weaponIdx;                  // 0x00
		unsigned __int16 stickerIndices[4];           // 0x02
		unsigned __int16 weaponClientLoadout;         // 0x0A
		unsigned __int16 weaponOthers;                // 0x0C
		unsigned __int8 weaponAttachments[13];        // 0x0E
		unsigned __int8 attachmentVariationIndices[29]; // 0x1B
		unsigned __int8 weaponCamo;                   // 0x38
		unsigned __int8 weaponLootId;                 // 0x39
		unsigned __int8 scopeVariation;               // 0x3A
		unsigned __int8 visualAttachmentHighAddr;     // 0x3B
	}; // Size: 0x3C (60)

	static_assert(sizeof(Weapon) == 0x3C);

	// =========================================================================
	// BgWeaponHandle (4 bytes)
	// =========================================================================
	struct BgWeaponHandle
	{
		unsigned __int16 m_mapEntryId;               // 0x00
		unsigned __int16 m_mapEntryIndex;             // 0x02
	}; // Size: 0x04

	static_assert(sizeof(BgWeaponHandle) == 0x04);

	// =========================================================================
	// PlayerActiveWeaponState (0x50 / 80 bytes per hand)
	// =========================================================================
	struct PlayerActiveWeaponState
	{
		int prevWeapAnim;                            // 0x00 (IW9 1.25: ps offset is 2140 for 0, 2264 for 1)
		int weapAnim;                                // 0x04
		int weaponPrevFireTime;                      // 0x08
		int weaponFireTime;                          // 0x0C
		int nextFireTimeCounter;                     // 0x10
		int weaponTime;                              // 0x14 (2160, 2284 iw9 1.25)
		int weaponDelay;                             // 0x18 2164
		int weaponStartingKickTime;                  // 0x1C 2168
		int weaponEndingKickTime;                    // 0x20 2172
		int weaponState;                             // 0x24 (2176, 2300 iw9 1.25)
		int weapHandFlags;                           // 0x28
		int weaponFrameTimeRemainder;                // 0x2C
		int rechamberNextFireTime;                   // 0x30
		unsigned int weaponShotCount;                // 0x34
		unsigned int meleeHitCount;                  // 0x38
		unsigned int ammoInClipBeforeReload;         // 0x3C
		int weaponChargeAmount;                      // 0x40
		int weaponChargeCooldownTime;                // 0x44
		int weaponFiredAtMaxCharge;                  // 0x48
		int queuedActionState;                       // 0x4C
	}; // Size: 0x50 (80)

	struct PlayerActiveWeaponState_IW9
	{
		PlayerActiveWeaponState legacy; // its pretty much the same make up for a lot of this
		char unk[44];
	}; // size is 124 (8B 89 ? ? 00 00 8B D1 44 8B 83 ? ? 00 00 0F)
	// IW9 is 124 maybe?

	struct playerState_s_IW9
	{
		char pad[2140]; // 0
		PlayerActiveWeaponState_IW9 weaponState[2];
	}; // ?

	static_assert(sizeof(PlayerActiveWeaponState) == 0x50);

	// =========================================================================
	// PlayerEquippedWeaponState (0x10 / 16 bytes per slot, 15 slots)
	// =========================================================================
	struct PlayerEquippedWeaponState
	{
		bool usedBefore;                             // 0x00
		bool dualWielding;                           // 0x01
		bool inAltMode;                              // 0x02
		char _pad03;                                 // 0x03
		int zoomLevelIndex;                          // 0x04
		bool thermalEnabled;                         // 0x08
		bool hybridScope;                            // 0x09
		unsigned __int8 offhandSlot;                 // 0x0A
		char _pad0B;                                 // 0x0B
		int slot;                                    // 0x0C
	}; // Size: 0x10 (16)

	static_assert(sizeof(PlayerEquippedWeaponState) == 0x10);

	// =========================================================================
	// SprintState (0x24 / 36 bytes)
	// =========================================================================
	struct SprintState
	{
		int sprintButtonUpRequired;                  // 0x00 796 (IW9 1168)
		int sprintRestore;                           // 0x04 800
		int sprintRestoreDelayStart;                 // 0x08 804
		int sprintDelay;                             // 0x0C 808
		int lastSprintStart;                         // 0x10 812 (IW9 1184)
		int lastSprintEnd;                           // 0x14 816 (IW9 1188)
		int lastSuperSprintStart;                    // 0x18 820
		int lastSuperSprintEnd;                      // 0x1C 824
		int sprintStartMaxLength;                    // 0x20 832
	}; // Size: 0x24 (36)

	static_assert(sizeof(SprintState) == 0x24);

	// =========================================================================
	// LightSample (0x02 / 2 bytes)
	// =========================================================================
	struct LightSample
	{
		bool bValid;                                 // 0x00
		unsigned __int8 value;                       // 0x01
	}; // Size: 0x02 (2)

	static_assert(sizeof(LightSample) == 0x02);

	// =========================================================================
	// UserCmdClientBits (0x1C / 28 bytes) - bitarray<200>
	// =========================================================================
	struct UserCmdClientBits
	{
		unsigned int data[7];                        // 0x00
	}; // Size: 0x1C (28)

	static_assert(sizeof(UserCmdClientBits) == 0x1C);

	// =========================================================================
	// usercmd_s (0x108 / 264 bytes)
	// =========================================================================
	struct usercmd_s
	{
		unsigned __int64 buttons;                    // 0x00
		unsigned int stateFlags;                     // 0x08
		int serverTime;                              // 0x0C
		int commandTime;                             // 0x10
		int inputTime;                               // 0x14
		int angles[3];                               // 0x18
		Weapon weapon;                               // 0x24
		Weapon offHand;                              // 0x60
		char forwardmove;                            // 0x9C
		char rightmove;                              // 0x9D
		char pitchmove;                              // 0x9E
		char yawmove;                                // 0x9F
		unsigned __int16 meleeChargeEnt;             // 0xA0
		unsigned __int8 packedControllerAim;         // 0xA2
		char selectedLoc[2];                         // 0xA3
		char selectedAngle;                          // 0xA5
		char remoteControlAngles[2];                 // 0xA6
		char remoteControlMove[3];                   // 0xA8
		char mlgSelectedLoc[2];                      // 0xAB
		char mlgSelectedAngle;                       // 0xAD
		LightSample lightSample;                     // 0xAE
		__int16 avoidForward;                        // 0xB0
		__int16 avoidRight;                          // 0xB2
		unsigned __int8 upmove;                      // 0xB4
		unsigned __int8 downmove;                    // 0xB5
		bool inputFromGamepad;                       // 0xB6
		bool isAlternate;                            // 0xB7
		__int16 vehAngles[3];                        // 0xB8
		float vehOrgX;                               // 0xC0
		float vehOrgY;                               // 0xC4
		float vehOrgZ;                               // 0xC8
		float gunPitch;                              // 0xCC
		float gunYaw;                                // 0xD0
		float gunXOfs;                               // 0xD4
		float gunYOfs;                               // 0xD8
		float gunZOfs;                               // 0xDC
		float rollSensitivity;                       // 0xE0
		__int16 scriptedMeleeTarget;                 // 0xE4
		unsigned __int16 airburstMarkDistance;        // 0xE6
		UserCmdClientBits sightedClientsMask;        // 0xE8
		unsigned __int16 extrapolationMax;           // 0x104
		unsigned __int16 interpolationMax;           // 0x106
	}; // Size: 0x108 (264)

	static_assert(sizeof(usercmd_s) == 0x108);

	// =========================================================================
	// playerState_s - Retail build layout (partial mapping)
	// =========================================================================
	struct playerState_s
	{
		char _pad000[0x0C];                          // 0x000
		int pm_type;                                 // 0x00C
		char _pad010[0x04];                          // 0x010
		unsigned int pm_flags[2];                    // 0x014
		unsigned int otherFlags[2];                  // 0x01C
		unsigned int linkFlags;                      // 0x024
		char _pad028[0x44];                          // 0x028
		int grenadeTimeLeft;                         // 0x06C
		char _pad070[0x150];                         // 0x070
		int clientNum;                               // 0x1C0
		char _pad1C4[0x158];                         // 0x1C4
		SprintState sprintState;                     // 0x31C
		char _pad340[0x1CC];                         // 0x340
		PlayerActiveWeaponState weapState[2];        // 0x50C
		BgWeaponHandle weaponsEquipped[15];          // 0x5AC
		PlayerEquippedWeaponState weapEquippedData[15]; // 0x5E8
		char _pad6D8[0x14];                          // 0x6D8
		int offhandGestureFlags;                     // 0x6EC
		char _pad6F0[0x08];                          // 0x6F0
		unsigned __int16 weaponHandleMapEntryId;     // 0x6F8
		char _pad6FA[0x0A];                          // 0x6FA
		unsigned int weapFlags[2];                   // 0x704
		float fWeaponPosFrac;                        // 0x70C
		char _pad710[0xA38];                         // 0x710
		unsigned int perks[2];                       // 0x1148
	};

	static_assert(offsetof(playerState_s, pm_type) == 0x00C);
	static_assert(offsetof(playerState_s, pm_flags) == 0x014);
	static_assert(offsetof(playerState_s, sprintState) == 0x31C);
	static_assert(offsetof(playerState_s, weapState) == 0x50C); // 1.20 is 1292
	static_assert(offsetof(playerState_s, weaponsEquipped) == 0x5AC);
	static_assert(offsetof(playerState_s, weapEquippedData) == 0x5E8);
	static_assert(offsetof(playerState_s, weapFlags) == 0x704);
	static_assert(offsetof(playerState_s, fWeaponPosFrac) == 0x70C);
	static_assert(offsetof(playerState_s, perks) == 0x1148);

	// =========================================================================
	// pmove_t - Retail build layout (partial)
	// =========================================================================
	struct pmove_t
	{
		void* vtable;                                // 0x000
		playerState_s* ps;                           // 0x008
		usercmd_s cmd;                               // 0x010
		usercmd_s oldcmd;                            // 0x118
		unsigned int tracemask;                      // 0x220
		char _pad224[0x124];                         // 0x224
		void* m_bgHandler;                           // 0x348
		char _pad350[0x30];                          // 0x350
		void* weaponMap;                             // 0x380
	};

	static_assert(offsetof(pmove_t, ps) == 0x008);
	static_assert(offsetof(pmove_t, cmd) == 0x010);
	static_assert(offsetof(pmove_t, oldcmd) == 0x118);
	static_assert(offsetof(pmove_t, tracemask) == 0x220);
	static_assert(offsetof(pmove_t, m_bgHandler) == 0x348);
	static_assert(offsetof(pmove_t, weaponMap) == 0x380);

	// =========================================================================
	// pml_t - Player movement locals (per-frame scratch)
	// =========================================================================
	struct pml_t
	{
		char _pad000[0x64];                          // 0x000
		unsigned int holdrand;                       // 0x064
	};

	static_assert(offsetof(pml_t, holdrand) == 0x064);

	// =========================================================================
	// Weapon State Constants
	// =========================================================================
	enum weaponstate_t
	{
		WEAPON_READY = 0,
		WEAPON_RAISING = 1,
		WEAPON_RAISING_ALTSWITCH = 2,
		WEAPON_DROPPING = 7,
		WEAPON_DROPPING_QUICK = 8,
		WEAPON_DROPPING_ALT = 9,
		WEAPON_DROPPING_ALT_AKIMBO = 11,
		WEAPON_FIRING = 16,
		WEAPON_FIRING_LAST = 21,
		WEAPON_RECHAMBERING = 50,
	};

	struct __declspec(align(8)) GPMove : pmove_t
	{
		bool m_isUserMoveWorker;
	};

	struct cg_t
	{
		void* idk;
		playerState_s* predictedPlayerstate; // 8
	};
}
