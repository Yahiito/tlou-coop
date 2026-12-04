# The Last of Us Part I — working notes

## Phase 0 triage (2026-11-19)

### Observations (with sources)
- Directory entry: kind `gap`, status `none`, checked 2026-10-16 (data/directory.yaml).
- Steam app 1888930 (https://store.steampowered.com/app/1888930/).
- Engine: Naughty Dog proprietary, closed x64 binary, no shipped netcode (directory entry; same family as the Part II write-up in games/the-last-of-us-part-2).
- No PC co-op mod found by web search on 2026-11-19 or GitHub repo search ("tlou coop").
- New single-player modding tools on Nexus (https://www.nexusmods.com/games/thelastofuspart1):
  "Mod Loader for The Last of Us Part I" (Declan7, 2026-11-17, mod loader + dev menu enabler);
  a mod that lets you play Joel's chapters as Ellie with Joel as AI companion (2026-11-08).
  Both suggest character/companion control is reachable — relevant for a "player 2 = companion" design.
- Precedent: Sony asked Speclizer's TLOU2 multiplayer mod not to be released (2026-09-14, PC Gamer).

### Unknown
- Owner's game build / store / exe SHA-256 (owner's install not connected yet).
- Whether the Nexus mod loader is open source and how it hooks the game.
- Repo issues/PRs mentioning this game: GitHub API access not enabled in this session.

### Path
- Path 2 (build from zero). Closed binary, no MP, no scripting → "very hard" row in triage.md.

## Game identity (owner's install, 2026-11-26)
- Store: Steam (pkgconfig.txt: `service=steam`, `sku=row`), Windows x64.
- `tlou-i.exe`: FileVersion 1.1.4.0, PE timestamp 0x685BEBE1 (2025-06-25), SHA-256 088d37aff3b8e3f65715e7e325547c07e6c4d794966c0573cd0f7af5c6c3503a
- `tlou-i-l.exe` (second exe, same version): PE timestamp 0x685BF099, SHA-256 3c9284ff5beddebbdec2d127ffb42ad3c488c8eea38c9a29718c32a09cdfbea3
- Data in `<game dir>\build\pc\main\*.psarc` (~90 GB). DX12. Imports XINPUT1_4, HID, steam_api64, EOSSDK, PSNAccountLinking, VERSION.dll.
- No anti-cheat strings found (EasyAntiCheat/BattlEye/Denuvo: none).

## Observations from exe strings (derived, not tested)
- Full dev menu code ships in the retail exe (93 devmenu strings, devmenu.cfg paths).
- Dev menu options of interest: "Joypad 1 Controls Game" (implies joypad index 0/1 routing exists),
  "Enable Joypad w/o Focus (for PC)" (useful for Parsec / background window), "Joypad Monkey" (built-in random-input bot → QA).
- Large buddy AI system (BuddyCombat, *ai-buddy-params-default*, buddy-lead) — the companion to be taken over.

## Research
- lolizei/TLOU1-Modmenu-Lenrete-modified-Dev-Menu: GitHub repo is empty (2026-11-26).
- skelebone208/tlou-mod-installer (MIT), w1zr outfit/ammo mods (MIT): asset mods, not engine hooks.
- perfidy-bristled-16990/...Enhancement-Suite: looks like a typical malware-lure repo. Do not download.
- Declan7 "Mod Loader" on Nexus: source unknown (Nexus page not fetchable from here).

## Constraints
- No shell on the owner's PC in this session: I can read/copy files and write files into the game folder only. The owner launches the game and reports.

## Mod loader (2026-11-26)
- Owner installed Declan7's "TLOU1 modloader 1.0.0" as a `version.dll` proxy (PE ts 2026-11-18, SHA-256 343d6d09cab4a1197ddedbe4cda55becb34c3a0a84413b24a1ecb9d43a76c4e2).
- Log (observed): 5 file-system hooks found by signature on 1.1.4.0, core.psarc mount seen. `LoadAsi=1` loads `<game>\*.asi` → our co-op code can ship as an .asi plugin.
- Set `EnableDevMenu=1` in modloader.ini (backup: modloader.ini.bak). Menu opens with Ctrl+~ (US layout) — AZERTY behaviour unknown.
- Next test (owner): restart game, open dev menu, find "Joypad 1 Controls Game" with 2 pads connected, report what happens.
- Dev menu confirmed working (owner, Ctrl+² with US layout). Build string on screen: `v4169145 t1xfinal-pc-1.1.5 rtm disc rtm @Jun 25 2025 steam` → Steam calls it 1.1.5 although FileVersion says 1.1.4.0.
- Dev menu root: Display, Rendering, Engine, Player Menu, Weapons, GUI, Gameplay, LED Keyboard Effects, Melee, Levels, Npc, Camera, Scripts, Cinematics, Tasks.
- Remote control (computer use) of the fullscreen game loses focus (desktop shell becomes frontmost); needs windowed/borderless mode.
- Remote control works when the game is brought forward with open_application; Discord/Overwolf overlays steal clicks. Dev menu: Up/Down/Return/Escape (some key presses dropped, send one at a time); mouse hover moves the cursor.
- Engine > Input > Joypad: Enable Joypad w/o Focus (for PC) [turned ON], Print Joypad State [ON], Print Joypad Analog State, Debug Unresponsive Joypad, Show Joypad Input Manager Debug, Allow L3 Dev Command Interference, Disable Controller Disconnect Screen, Enable Joypad IO Output TTY, Enable Joypad API Debug.
- "Joypad 1 Controls Game" is NOT in the main dev menu: its string sits with CreateQuickMenu (Teleport Player, Manual Camera, Debug Fly, Super Pause...) → it's in the Quick Menu (devmenuq). Likely a dev convenience that hands control to pad index 1 instead of pad 0 (derived, untested) — not a 2-player mode, but proves per-pad routing.

## Static analysis (capstone, tlou-i.exe 1.1.5 / SHA 088d37af…)
- Quick Menu built in `CreateQuickMenu` (src path t1x/src/game/quickmenu.cpp). "Joypad 1 Controls Game" item created at RVA 0x131b4bb, callback RVA 0x16a5ec8.
- Callback: obj = RVA 0x5f7710() (input/joypad manager getter); on activate (msg 5) calls RVA 0x6002a0(obj, flag) which writes obj+0x5d8 = flag and remaps logical pads using obj+0x5d4 (+2/+4 offsets) into an array at singleton(1)+0x540, stride 0x2430 per pad (RVA 0x3de58c(1,0) returns it).
- Derived: the engine keeps a separate state block per joypad and can route which physical pad drives the game. Second pad state should be readable from that array → source for player 2 input. Unverified at runtime.
- Tools: capstone + own xref script in the cloud workspace; no Ghidra yet.

## Session 2026-11-26 ~00:45
- Saves backed up (profile only, SAVEFILE0P; no story saves yet) to `%USERPROFILE%\Saved Games\The Last of Us Part I\_sauvegarde-claude-2026-11-26` and in the workspace.
- "Création des nuanceurs … %" on the title screen is shader compilation, not story progress.
- Dev menu hotkey sent remotely as Ctrl+ù (VK_OEM_3 on AZERTY). Dev menu > Tasks > Play Task > outskirts > `out-downtown-tilted-building-approach` loads Joel + Tess + Ellie in the rain (works).
- Retail Npc menu only has "AI Frame..." (Debug Draw AI Frame, AI Quality, Debug Mode).
- CharacterControlMgr ("Allow Control Of Selected Npc" = bool at mgr+0x22c, menu builder RVA 0x1241790, Evaluation/draw RVA 0x124256c): NO code or pointer references → dead code in retail, not reachable from the menu. Not a shortcut.
- Better lead: StickDriveSkill (t1x/src/game/ai/skill/stick-drive-skill.cpp). Script native `npc-request-stick-drive` at RVA 0x153db20: takes an npc + reference object + two vectors, builds `AiStickDriveRequest` (ctor RVA 0x15ce3d4) and posts it through npc+0x3290 (vtable call [0]) then writes a 32-byte value at [npc+0x3290]+8. Derived plan: from an .asi plugin, each frame read pad #2 stick and issue the same request on the buddy NPC → player 2 steers Ellie with the AI locomotion. Unverified.
- Computer-use pain points: fullscreen game, Xbox Game Bar and Discord/Overwolf overlays steal focus; key presses sometimes dropped.

## Input findings (2026-11-26 00:40)
- Owner test (observed): with 2 pads connected, BOTH pads move Joel → the game merges all pads into the player.
- Imports: XINPUT1_4 ordinals 2/3/4 (GetState/SetState/GetCapabilities), HID.DLL + SetupAPI (native DualShock 4 / DualSense via HID), user32 RawInput.
- Built diag plugin `tlou-coop.asi` v0 (mingw, src in local workspace): IAT hooks XInputGetState, CreateFileW (logs hid# opens), ReadFile (counts HID reads), logs to `<game>\tlou-coop.log` every 2 s. Optional `[Diag] HideXInputUser=N` in tlou-coop.ini hides XInput user N from the game. SHA-256 57353ff9a7fed813c9ed75502898edd4d19646d4812ca8a42145be5abd067804. Not yet run.
- Diag v0 run (observed, 00:42): asi loaded by modloader (also once in launcher.exe). XInput user 0 AND user 1 both connected, ~730 polls/s each → with Steam Input on, both DS4 pads reach the game as XInput pads 0 and 1. No Sony HID device (vid_054c) opened; only HID 0 (vid_0a73, not a pad) is read. → pad isolation = hide XInput user 1 from the game.
- Set tlou-coop.ini `HideXInputUser=1`; awaiting owner test (pad 2 should no longer move Joel).
- Steam showed "Contrôleur utilisant Steam Input" notice for DualShock: Steam Input enabled for PlayStation pads.
- (observed 00:45) HideXInputUser=1 active: log shows user 1 "(hidden from game)", game polls it less. Owner restarted game. In-game confirmation that pad 2 no longer moves Joel: pending.

## Script natives / names (derived from static analysis)
- StringId64 = FNV-1a 64 of the name (verified: hashes of ellie, tess, joel, player, buddy, npc-request-stick-drive all present in exe). SID("ellie")=0xc7b0f9ad15cf8832, SID("player")=0x4580fab03b7eb9c0, SID("tess")=0xf9e6dfef197c1f40.
- Native ABI (from npc-request-stick-drive @0x153db20): native(ScriptValue *ret, int argc, uint64 *argv, ctx). Arg parser object: [0]=argv, [8]=argc, [0xc]=index, [0x18]=ctx.
- npc-request-stick-drive args (parser order): npc symbol → Npc* (via 0x13c1828(*(base+0x6433180), sid), fallback process lookup), game-object symbol → handle, point* (vec4), point* (vec4), symbol. Builds AiStickDriveRequest(handle, point1), posts via (*(npc+0x3290))->vtbl[0], stores f(point2) at brain+8 and the symbol after it. Exact meaning of args: unknown.
- Code at RVA ~0x61d000 compares against SIDs player/ellie/tess (a character list).
- Risk: natives must run on the game's update thread; XInputGetState is polled ~730/s, probably from an input thread → need a per-frame main-thread hook before calling natives.

## Session end 2026-11-26 01:09 — state
- Installed: `<game>\tlou-coop.asi` (v2, SHA-256 1a2dbc06a05d2486a0a031d3eb0fef521e40f4a44bf4cbe7a4c6e3f454dd9c13) + `tlou-coop.ini` ([Coop] HideXInputUser=1, DriveXInputUser=1, Buddy=ellie). Source: /home/claude/tlou-coop/src/tlou_coop.c (workspace).
- v2 hooks Eval of HeelFollow/Explore/Melee/Mourn/Script/StickDrive skills (verified slots) + XInputGetState.
- Crash lesson: calling NpcManager::FindNpcByUserId from a non-game thread during startup crashed the game twice → only call it from the Eval hook.
- Observed (previous v2 build): Ellie found (FindNpcByUserId(SID("ellie")) non-null), her skills evaluated ~30/s; original-function mapping was wrong (fixed in current build, untested).
- NEXT: owner pushes pad-2 left stick in-game → check log for "move-in-direction" lines and whether Ellie moves; tune direction frame (FlipX) and speed. Then: block Ellie's own AI follow while driven, camera-relative direction, actions (aim/shoot/crouch).
- To reload test scene: dev menu (Ctrl+ù remotely / Ctrl+² US layout) > Tasks > Play Task > outskirts > row "out-wasteland-broken-bridge-igc-complete" (click + Return).

## 2026-11-26 evening — FIRST CONTROL OF ELLIE
- Skill Eval is NOT a per-frame hook (Explore evaluated only at load, ~270-560 calls). Switched to inline hook of `Npc::Update` (RVA 0x1413CB4, 14-byte prologue 48 8b c4 48 89 58 10 48 89 70 18 57 41 54 relocated to a trampoline). Ellie pointer cached from the Eval hook (FindNpcByUserId only called there).
- (observed, owner) pad-2 left stick → Ellie moves (native npc-move-in-direction, ~33 calls/s, ret=1). She always runs (speed arg 1). Pad 2 no longer moves Joel.
- Camera: camera-get-locator native reads cam = (*(base+0x6433100))->vtbl[0xD8/8](); locator at cam+0x180 (pos) / +0x190 (quat xyzw). v2.1 makes stick camera-relative (CameraRelative=1) and walk below RunThreshold=0.75 (speed 0). Untested.
- (22:00-22:23) Fixes: camera dir from camera-get-dir-through-reticle (player=GetPlayer(RVA 0x3D5F10)(base+0x5ECAA80); DirThroughReticle(RVA 0x19A31E4)(*(player+0x3380), &out)); move-in-direction vector is WORLD space (it rotates by npc+0x1A0 = parent-relative identity). Npc world pos +0x1B0, world quat +0x1C0. The object from vtbl[0xD8] of *(base+0x6433100) is the player, not the camera.
- Owner: Ellie only obeys once her AI move ends → v2.3: buddy looked up in Npc::Update (FindNpcByUserId, 2x/s; safe there), skill-enable mask at [npc+0x3110]+8 cleared for Follow(47)/Explore(48)/Lead(49) every frame (registry [npc+0x30F0]+8, names at +0x70), npc-stop (RVA 0x1543C94, 1 arg) sent when pad-2 stick leaves rest. Ellie skill list: 0 Script, 26 CloseRange, 31 BuddyCombat, 32 BuddyThrow, 33 Sneak, 47 Follow, 48 Explore, 49 Lead, 50 SniperWatch, 55 Idle. Script skill (story moves) left on.
- (22:29, observed by owner) v2.4 WORKS: pad-2 left stick moves Ellie immediately, camera-relative directions correct, she stops when the stick is released (npc-stop on release), no longer wanders on her own (Follow/Explore/Lead masked). Pad 2 does not move Joel. Plugin SHA-256 da661068b8598f1e3e834078a21126300f00ea97fed00ba6ad7dcb19a2cc8ad4.
- NEXT candidates: walk/run check, actions (crouch npc-crouch, aim npc-aim-at-point, attack/throw), camera toggle to Ellie, Parsec test with a remote friend, story-script moments.

## Split-screen investigation (2026-11-26 22:40)
- Strings "Switch on split screen mode" / "Hack separate split screen mode camera" live in the "Half Resolution Upscale..." debug submenu (mode var RVA 0x38DA850: 0 off, 1 split-screen comparison, 2 full frame; hack-camera bool RVA 0x38DA9E0, referenced only by the menu). "Split Screen Debug" = "Debug modes are only applied to half the screen". → image-comparison tools, NOT a 2-player mode.
- Retail Rendering dev menu only has Stats / PSO Cache / PSO Pre-Loading / Scalability; the upscale submenu is not attached.
- Conclusion: no built-in two-camera rendering. True split screen = render the scene twice per frame (two cameras, two viewports) by hooking the renderer. Large, uncertain; halves GPU budget (~66 fps now at DLSS Quality → ~30-35 expected).
- v2.5 also deployed: Buddies fallback list, RT=throw brick / RB=throw bottle via npc-buddy-request-throw-at-point (RVA 0x1529D40; args npc, point*, item SID, float in (10,30), bool). Untested.
- Owner requests (pending): climbing for Ellie (idea: drive with npc-move-to RVA 0x1539AB0 toward pos+dir*3m so pathing uses traversal action packs; args npc, target(parser 0x242ABC4, type unverified), int, int, symbol, bool, bool, symbol), pick up items for Joel, play Tess when Ellie absent (done in v2.5, untested), split screen (big).
- Session paused by owner 22:38.

## 2026-11-27 01:00-01:30 (autonomous)
- v2.6: virtual pad 2 test harness: write "LX LY BUTTONS RT MS" to `<game>\tlou-coop-cmd.txt` (consumed within 100 ms). Lets Claude test without the owner.
- Tess (observed via virtual pad, mil-city-past-the-fence): "player 2 now controls: tess", she moves camera-relative. Buddy fallback list works.
- Throw (npc-buddy-request-throw-at-point, item "brick") on Tess: request accepted, nothing thrown (native always returns 0). Probably needs combat / a held throwable. Open.
- BoundFrame layout (from 0x1F123B0 validity + 0x1F120AC): +0 magic 0x7FCCCCCC x2, +8 binding (0 = world), +0x10 local pos, +0x20 local quat, +0x30 parent pos, +0x40 parent quat; NPC's own at npc+0x180.
- Path mode (Cross/A held + stick): copy npc+0x180 BoundFrame, move +0x30 by dir*PathDistance(3 m), call npc-move-to (RVA 0x1539AB0, argc 3: npc, bf*, speed) every 250 ms → ret=1, Tess walks the computed path (observed). Climb/jump over action packs: not yet observed (no ledge in the test spot).
- Pickups for Joel: not started (needs a way to enumerate pickups near the companion).
- Pickups research: `player-apply-pickup` (RVA 0x19CB32C, 1 arg: game object) gives a pickup to the player via (*(player+0x31B8))->vtbl[0x1C0](pickup). Missing piece: finding pickup objects near the companion. count-ammo-pickups-within-region uses region mgr (*(base+0x6433130)) + process mgr (*(base+0x6433198), iterate RVA 0x1F5D2A8). Plan: iterate processes, filter pickup type by vtable, distance to companion < 2 m, on Square press call player-apply-pickup.
- Split screen: see section above; no built-in 2-player mode. Needs renderer hooks (two camera passes + viewports). Not started.

## Camera work (2026-11-27 night)
- CameraManager instance = *(base+0x6433100) (most common rcx for camera-manager.cpp methods); vtbl[0xD8] = current camera control.
- Strafe camera target getter RVA 0x16B0AEC(cam, bool fallback): resolves handle at cam+0x1A8 (handle = {block*, id}; obj = block->+8, id == obj+0x98), type-checks bit *(u32*)(base+0x362F218) in obj->[+0x50]+0x28 bitset, falls back to GetPlayer. Hooked (15-byte prologue).
- Companions FAIL that type check (player-only). Forcing the companion as camera target crashed the game on the first swap (crash_sentinel). CamForceSwap now 0 by default.
- Next idea (built, untested, OFF by default with ini RenderCamShift=1): hook RenderCamera::SetupCamera RVA 0x1F0DAD4 (rc, Point* pos, Quat* rot, ... stack floats) via asm thunk; for callers inside RVA 0x11E0A40..0x11E1400 add (companion pos - player pos) to the camera position when the BACK toggle is on. Logs caller return addresses.
- 2026-11-28: installed safe build (SHA-256 ef11d20a…): forced swap off, render shift off.

## Camera per character (2026-11-28 evening)
- Main view: `SetRenderCamera(screenIndex, RenderCamera*)` RVA 0x1F0D9E0 copies into `s_primaryRenderCamera[2]` (0x65815C0, stride 0x3D0).
  Hooking it for screen 0 and moving the camera (pos +0x340, basis +0x310/+0x320/+0x330, then `RenderCamera::UpdateMatrices` 0x1F0B070(cam, NULL))
  puts the view behind Ellie. WORKS (SELECT on pad 2). Right stick of pad 2 adds a yaw.
- The earlier SetupCamera hook only touched shadow / aim-assist cameras (no visible effect).
- Hidden 2-screen support in the engine: `kMaxCameraManagers = 2` (CameraManager::GetGlobal, handles at 0x4729AA8),
  player handles per screen at 0x5ECAA80 (+16 per screen), screen views at 0x3BD76D0 (stride 0x420, camera at +0x40).
  Screen 1 camera manager EXISTS at runtime; screen 1 player handle is empty.
- Render settings struct 0x38DA770: +0 view mode (1 normal), +4 override, +8 configured (update fn 0x41D5B0).
  Mode 2 = "split screen mode" (renders half width, shown stretched); +0xE0 = half-res flag; +0x270 (0x38DA9E0) "Hack separate split screen mode camera".
  In mode 2/3 the frame setup calls SetRenderCamera(1, screen-1 camera) — next: feed Ellie's camera there and find the compositing.
- Crash found: hk_CamTarget read the companion through a stale pointer during a checkpoint load → removed (only with CamForceSwap) and
  positions are now checked (finite, fresh < 250 ms) before moving the camera.

## 2026-11-29 — direct checkpoint load and split-screen experiments
- `TASK <menu> <task>` command: calls the smoke-test `PlayTaskRaw` (RVA 0x1362748, "play-task %s %s"), which walks the dev menu path
  `Tasks|Play Task|<menu>|<task>`. The retail game never allocates its state object (*(base+0x480AD68)); the plugin allocates a zeroed
  4 KB block first. Menu names have no trailing "..." (e.g. `TASK outskirts out-downtown-tilted-building-approach`). Called from the
  SetRenderCamera hook (runs every frame, even on menus; XInput is not polled when no pad is connected).
- `GetCurrentRenderCamera` (0x1F0C444): in view mode 2 the engine picks s_primaryRenderCamera[frameNumber % 2] → the engine's split
  screen alternates frames. Setting mode 2 + Ellie camera on screen 1 did not show screen 1 by itself (presentation unknown).
- `ALT 1` experiment (every other frame from Ellie's camera on screen 0): works, but DLSS/TAA and motion blur mix both views → heavy
  ghosting. A real split screen this way would need temporal effects off + a D3D12 Present hook compositing the two halves (30 fps each).
- Deploy note: device_commit_files can send a stale copy if called right after writing the file — verify with md5 after staging back.
- 2026-11-29: companion camera + right-stick yaw verified in game (no crash); the virtual pad accepts an optional 6th value (RX).
- 2026-11-29 throws: npc-buddy-request-throw-at-point queues a request in the buddy combat/throwing logic (npc+0x3518, post fn 0x14BBC3C).
  The queue is consumed by BuddyCombatSkill (buddy-combat-skill.cpp: HoldPosition::NotifyOfThrow, ~0x15D98B4) → throws only happen in
  combat. Tested on Ellie outside combat and at the start of out-downtown-tilted-building-infected-cafeteria-fight (not engaged yet): no
  throw. Same skill has `Supply::OnEnter` + "BehaviorGift" = the buddy handing supplies to the player — lead for "pick up items for Joel".
- The companion camera survives a checkpoint load (no crash with the freshness check).
- 2026-11-29 evening, alternate-frame split screen, round 2:
  - Mode 2 + Ellie camera on screen 1, 6 captures in a row: only Joel's view is ever shown (brief stretched frame on switch). The engine's
    hidden split screen does not present screen 1 on PC.
  - Streamline pointer slot *(base+0x48D8710) (slSetConstants, SL 1.x signature (constants, frameIndex, id)) stays NULL at runtime → DLSS
    is not driven through it; wrapper never installed.
  - Engine TAA bool at 0x38DB514 (render settings +0xDA4): POKE 0 turns TAA off AND switches DLSS off (overlay line disappears).
  - Render settings by name: SetRenderSettingBool(NULL, SID(name), value) RVA 0x1F02EA8 — command `RSB <name> <0|1>`. Names:
    post:enable-temporal-aa, post:mblur-enable, post:mblur-blur-enable, post:mblur-wip-enable (+ many post:dof-*, post:mblur-*).
  - With TAA/DLSS off and those motion blur settings off, alternating Joel/Ellie frames is still smeared (directional blur) → remaining
    blur probably from the player's Motion Blur option or other temporal passes. Not solved.
  - Remaining plan for a real split screen: kill all camera-motion-based effects for the alternated frames + D3D12 Present compositing.

## 2026-11-29 18:00 — SPLIT SCREEN WORKS (Joel left, companion right)
- Recipe (commands): `POKE8 38db514 0` (engine TAA off → DLSS off too), `ALT 1` (every other frame from the companion camera),
  `SPLITSCREEN 1` (compositor).
- Motion blur fix: SetRenderCamera (0x1F0D9E0) copies the previous primary camera into s_prevRenderCamera[idx] (base+0x65821E0,
  stride 0x3D0) before installing the new one. With alternating views that "previous" camera belonged to the other character → giant
  motion vectors. The plugin keeps one history per view and writes back the view's own previous camera after each call (engine copy
  fn 0x11D9410). Result: both views crisp.
- Compositor (src/split_d3d12.c): a dummy D3D12 device + swap chain on a hidden window gives the DXGI swap chain vtable → Present (slot 8)
  and Present1 (slot 22) patched; the command queue vtable slot 10 (ExecuteCommandLists) is patched to capture the game's last DIRECT
  queue (the swap chain is wrapped by Streamline, GetDevice(queue) fails). Each Present: copy the centre half of the back buffer into the
  left/right half of a persistent texture (view = present parity, PHASE 0 is correct), copy the texture back, then present.
- Each view runs at ~half the frame rate (~32 fps at 64 fps). Views are centre crops (narrower horizontal FOV).
- One-button split screen: ini `SplitScreen=1` → pad 2 BACK/SHARE toggles it (TAA byte off + ALT + compositor). In split mode the
  right stick yaw and the camera-relative movement use the companion's camera. Verified in game (yaw + walking forward).

## 2026-11-29 evening — companion gameplay
- NPC fields: user id SID at npc+0xB8 (alt name +0xC8), faction byte at npc+0x288 (npc-get-faction-id), IsDead = vtable +0xE08.
  Observed in out-downtown-tilted-building-infected-cafeteria-fight: Ellie & Tess faction 4, infected faction 3.
- The plugin records every NPC seen by Npc::Update (pointer, sid, faction, pos) → nearest living NPC of another faction.
- X/Square: npc-debug-only-buddy-melee-test (0x152BD20, args buddy sid, target sid) → writes the target handle into
  [buddy+0x3518]+0x540 (buddy melee target). Called OK (log), visible result needs combat engaged — untested in a real fight.
- RT/RB: npc-buddy-request-throw-at-npc (0x1529B08: buddy, target, item symbol, float 10..30, bool, bool) on the nearest enemy.
- B/Circle: pickups near the companion: process walk 0x1F5D2A8(procMgr=*(base+0x6433198), root=procMgr+0x1C0, cb(proc,ctx), ctx, 0),
  type test IsKindOf(*(proc+0x50), SID("ProcessPickup")) 0x1FE9930, pickup cast 0x170E7EC, world locator of pickup+0x180 via 0x1F120AC.
  Given to Joel like player-apply-pickup (0x19CB32C): owner = *(obj+0x5A8) → vtbl[0xD0](owner, handle(player)); inventory =
  *(player+0x31B8) → vtbl[0x1C0](inv, obj, 0, 0, 0, 0, 0). First test: 0 pickups within 2.5 m (nothing nearby) — giving untested.
- Inventory: the game has one backpack UI (Joel, pad 1). The companion has no inventory in the game.

## 2026-11-29 21:00 — cleaner split screen
- Compositor now draws with a tiny shader (D3DCompile from d3dcompiler_47.dll, root sig = SRV table + 4 root constants + static
  linear sampler): back buffer → copy texture → drawn scaled into its half of an RT texture → black divider (ClearRenderTargetView rect)
  → copied back. Layout 1 = whole frame at half size, letterboxed (HUD/subtitles visible); layout 0 = centre crop.
- The view of each frame is now derived from the Present counter at SetRenderCamera time: view = (presents + SplitLatency) & 1 and the
  compositor shows present n in half (n & 1). SplitLatency 0 is correct on this PC (checked again after a pause).
- "Live" flag: the plugin only alternates/composes while the companion position is fresh (Npc::Update running) → pause menu, menus and
  loading screens are shown full screen, untouched (verified with the pause menu).

## 2026-12-03 — player 2 camera independent + auto path mode
- Player 2 camera no longer follows Joel's camera: own yaw/pitch (right stick X/Y of pad 2), orbit at CamDistance behind the
  companion, CamHeight above her feet. Built from a copy of Joel's render camera: basis rotated (pitch around the horizontal axis,
  then yaw around world up, Rodrigues), position replaced, UpdateMatrices. Look sign of +0x330 checked against Joel's reticle look.
  Initialised from Joel's look when split screen / companion camera turns on. Movement uses the player 2 yaw.
- Stuck detection: stick pushed but < 0.25 m in 0.6 s → path mode (npc-move-to toward the stick direction) for 2 s, so she can use
  the navigation the AI uses (shallow water etc.). Untested in the water spot yet.
- Virtual pad: optional 7th value = right stick Y.
- 2026-12-03 water test (Tess, outskirts fence/basketball court with shallow water): stuck detection fires (path mode for 2 s, 3x) but npc-move-to does not take her through the water either; the companion's own route refuses that water. Owner confirmed: "elle traverse pas".
- Next: Y / Triangle = rejoin Joel via npc-teleport-to (native table: fn RVA 0x1544EFC, argc 2: npc symbol, target parsed by 0x242ABC4 = same BoundFrame form as npc-move-to; calls npc vtable +0x1378(npc, bf, 1, 1, 1)). Built in, NOT yet deployed/tested. Other teleport natives: npc-teleport 0x1544CD8, disable-buddy-teleport 0x15219FC.
- Throws at a point (no enemy) return 0: the game only runs companion throws in combat.
- 2026-12-05: teleport version tested by owner: it works (she appears behind Joel) but he prefers her to walk. Replaced: Y / Triangle toggles "AI follow": the Follow/Explore/Lead skill bits are put back (saved before coop cleared them) so her own follow AI walks her to Joel (the bot crosses water itself); touching the left stick of pad 2 ends it and gives control back (npc-stop on grab).
- 2026-12-05 owner test, split screen: views sometimes swap for a frame ("épilepsie", P2 camera cuts/changes very fast) and the other character's view shows up. Cause (likely): the view of a frame was taken from the Present counter at SetRenderCamera time, which jitters against the render thread. Fix: strict alternation per prepared frame k (view = k & 1); the compositor shows view (n - d) & 1 with d = most frequent (Present count - k) over the last 32 frames. Diagnostics in the 3 s status line ("frame sync").
- Owner wants full-height left/right halves: layout 0 (centre crop) is now the default, with a wider FOV in split screen (SplitFov=130 %, command FOV n, FOVOFF to force the field). RenderCamera +0x350..+0x35C feed the projection in RenderCamera::UpdateMatrices (0x1F0B070 -> 0x1F0B500, flag byte +0x3B0: bit0 = explicit matrix?, bit1 = perspective path); which of the four is the FOV is detected at runtime (logged "camera 0x350..0x35C").
- 2026-12-05 measured: RenderCamera +0x350 = 1/aspect (0.5625), +0x354 = vertical FOV rad (1.3032), +0x358 = near (0.24), +0x35C = far (5000). First build widened +0x350 by mistake (auto-detect); fixed live with FOVOFF 852, now hard-wired to +0x354. Owner: still too close at 130 % -> default SplitFov=170. Frame sync measured ~5 jitter events/s (2 frames between presents + a present without a new frame) = the old flicker cause; owner confirms the flicker is gone with strict alternation ("quelques petits bugs mais sans plus").
