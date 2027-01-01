# cicada engine patches

the DLL source code that is used with the [cicada GSC mod](https://github.com/g-rl/cicada). 

this should support every JUP build like [how neura's engine does it](https://github.com/g-rl/nengine). JUP is pretty much one-to-one to IW9.

- **you must own a license to the game(s) in order to use cicada.**
- cicada (neura)'s engine and GSC will *always* be **free** and **Open Source** for anyone
- cicada is only usable offline and is not to be used as "cheats" or "hacks"
- *cengine uses AI-assisted research for custom GSC loading, builtins, and weapDef xanim remapping*. if you do not like this, you can check out [nengine (neura's engine)](https://github.com/g-rl/nengine) which has **no** AI code in it and is 80% of what cengine is. 

## how to compile
1. run `generate.bat`
2. go to `build/` folder, open the .SLN file for Visual Studio 2026
3. build Debug x64
4. drag `HID.dll` into the game folder (for Black Ops 7, the `cod25` folder), and you're done
5. if you used an older build, delete its `XInput9_1_0.dll` from the game folder so the mod does not load twice. for Black Ops 7 with Kronos, keep `XINPUT9_1_0.dll`, because that file belongs to Kronos

## features
- [everything neura's engine](https://github.com/g-rl/nengine/blob/main/README.md?plain=1#L17-L21) has is built in
- discord RPC
- custom GSC builtins (gsc_builtins.cpp)
- persistent GSC storage (store.cpp)
- weapDef XAnim remapping (weapon_anim.cpp)

### credits
- [mjkzy](https://github.com/mjkzy) - engine research & start of GSC menu
- blue - cronus & player mechanics research
- [hinatyu](https://x.com/hinatyu) - extremely useful resources for reverse engineering newer games
