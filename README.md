# cicada engine patches

the DLL source code that is used with the [cicada GSC mod](https://github.com/g-rl/cicada). 

this should support every JUP build like [how cengine does it](https://github.com/g-rl/cengine). JUP is pretty much one-to-one to IW9 and most of the same stuff from cengine works here.

- **you must own a license to the game(s) in order to use cicada.**
- cicada (neura)'s engine and GSC will *always* be **free** and **Open Source** for anyone
- cicada is only usable offline and is not to be used as "cheats" or "hacks"

## how to compile
1. run `generate.bat`
2. go to `build/` folder, open the .SLN file for Visual Studio 2026
3. build Debug x64
4. make sure it is named XInput9_1_0.dll, drag into game, and you're done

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
