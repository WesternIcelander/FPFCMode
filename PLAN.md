# PLAN: FPFC mode for Beat Saber on PS4

## Goal

A GoldHEN plugin that adds a **first-person flying controller (FPFC) mode** to Beat Saber on PS4, so the game can be driven from the TV while the PSVR headset sits on the desk:

- Look and move with a USB mouse and/or the DualShock 4.
- Point at and click menu UI without PS Move controllers.
- Keep the game running while the headset isn't worn (no "headset removed" pause).
- Toggle FPFC on and off at runtime.

The main user is the CustomMaps mod (`../CustomMaps/`). Agents working on it should be able to check that custom levels appear, that covers and previews load, and that a level starts and spawns notes, without anyone putting on the headset.

## Status (2026-12-16)

| Area | State |
|---|---|
| Game dump | ✅ Complete: `../GameDump/CUSA12878-app0` (base) and `../GameDump/CUSA12878-patch0` (2.04) |
| Build environment | ✅ Docker Desktop 28.5 (Hyper-V backend). ✅ Build image `ps4-goldhen-build` (Dockerfile in the shared submodule, `external/goldhen-il2cpp-bridge/docker/`; wrapper `docker/build.sh`) builds GoldHEN's plugin template |
| Console access | ✅ `ps4` MCP: FTP, klog, screenshots, app launch/quit, virtual pad (attach first, see "Test loop") all used successfully |
| IL2CPP dump | ✅ Done (step 3): PS4 dump + PC decompile, built-in FPFC confirmed present |
| Plugin code | ✅ Step 5: built-in FPFC on, and the game starts **without a PSVR** straight to the main menu (no button presses). ✅ Steps 6–9: no pause without a headset, DS4 / NetPad drives FPFC from the menu into a level, and `fpfc.ini` (`enabled` on / off / auto). ✅ Step 10: pause / restart / menu / level end in a level. ✅ Step 11: command socket lists and clicks the UI. All steps done, and `auto` verified with and without the PSVR |

## Environment

- **PS4:** firmware 9.00, **GoldHEN v2.4b18.10** (upgraded from 2.4b18.5 on 2026-12-16). GoldHEN's plugin loader is enabled (`PluginLoader_Enabled = 1`). `/data/GoldHEN/plugins.ini` is currently empty, and `/data/GoldHEN/plugins/` holds only the stock GoldHEN plugins.
- **Game:** CUSA12878, patch 2.04 (the last PS4 update). The closest PC builds are 1.40.5 / 1.40.6 (see `../GameDump/info.txt`).
- **Input hardware:** a USB mouse can be plugged into the console. The DualShock 4 is available, and the MCP also provides a virtual one.
- **Video:** a ShadowCast 2 Pro capture card on the dev PC, shown in OBS as "Projector - Source: ShadowCast 2 Pro".
- **`ps4` MCP server**, which agents use for everything on the console:
  - `ftp_*`: upload, download, list and read/write text (GoldHEN FTP on port 2121).
  - `klog_start` / `klog_read`: kernel/debug log (port 3232), with grep and incremental reads.
  - `ps4_screenshot`: a frame from the OBS projector window.
  - `app_launch` / `app_quit` / `app_list`, `pkg_*`, `payload_send`.
  - `pad_*`: a **virtual DualShock 4** through the NetPad payload (`pad_start`, `pad_press`, `pad_stick`, `pad_sequence`).
- **Dev PC:** Windows 10 IoT Enterprise LTSC 2021. Installed: Docker, Git, CMake, Node 24, Java 25, .NET SDK 10, curl. Not installed: Python, and any native clang/make. In Git Bash, prefix `docker` commands with `MSYS_NO_PATHCONV=1` or bind-mount paths get mangled.
- **PC Beat Saber (vanilla, for reference):** `D:\Software\BSManager\BSInstances\1.40.5` and `D:\Software\BSManager\BSInstances\1.40.6`. Managed DLLs are in `Beat Saber_Data\Managed` (216 each). `Main.dll` differs between the two, so diff them when a PS4 detail is ambiguous.

## What the dump tells us

| Item | Finding |
|---|---|
| Unity | **2022.3.33f1** (string in `eboot.bin`) |
| Game code | `CUSA12878-patch0/Media/Modules/Il2cppUserAssemblies.prx` (84 MB). `eboot.bin` is the Unity player. Both are decrypted ELFs (type `0xFE10`, SCE dynamic). |
| Metadata | `CUSA12878-patch0/Media/Metadata/global-metadata.dat` (16.3 MB, magic `AF1BB1FA`, **v31**). Always pair patch files with patch files. The base `app0` metadata (8 MB) is v1.00, and the patch's `Native/Data/Metadata` copy is a 0-byte stub. |
| IL2CPP API | `il2cpp_*` exports are present in `Il2cppUserAssemblies.prx`, so the plugin should be able to resolve classes and methods **by name at runtime**. |
| Input | The player imports `libScePad`, `libSceMouse` (`sceMouseRead`), `libSceHmd` and `libSceVrTracker`. Managed icalls exist for `Input.GetKeyInt`, `Input.GetMouseButton*`, `Input.mousePosition` and `Cursor.lockState`. `Unity.InputSystem` is bundled. |
| XR | Legacy `UnityEngine.XR.InputTracking` / `InputDevices`, `XRDisplaySubsystem`, `UnityEngine.SpatialTracking` (TrackedPoseDriver) and `PSVRXRSDKPlugin.prx` are all present. |
| Scenes | Only 2 build scenes (`GameLoader`, `SplashScreen`). Everything else loads through Addressables (`StreamingAssets/aa/PS4`, 138 live bundles). |

### Empty files in the patch dump

The patch has 1,506 zero-byte files. All of them are deletion stubs. A cumulative PS4 patch also empties files that *earlier patches* added, so a stub doesn't need a counterpart in base.

| Empty files | Count | Why they're stale |
|---|---|---|
| `StreamingAssets/aa/PS4/*.bundle` | 1,244 | `catalog.json` references exactly the 138 non-empty bundles and none of the empty ones |
| `level2`–`level47`, `sharedassets2+`, and their `.resS`/`.resource` | ~250 | Not in the scene list. `sharedassets0/1.assets` don't reference their empty `.resS` |
| `PSNCommon.prx`, `PSNCore.prx` | 2 | Merged into `PSN.prx` |
| `PS4NativeUserSwitchPlugin.prx` | 1 | Exists in base, removed in the patch |
| `lib_burst_generated.txt`, `params_map.txt`, `.gitkeep`, `platform_native_link.xml` | 4 | Placeholder or empty files |

**Rule for future redumps:** an empty patch file counts as a failed dump only if something in the patch still references it. Check the Addressables catalog, the scene list and module imports.

## Approach

### Architecture

```
GoldHEN plugin (fpfc.prx, OpenOrbis C/C++)
 ├─ bootstrap: wait for Il2cppUserAssemblies.prx + il2cpp_init, resolve il2cpp_* exports
 ├─ il2cpp bridge: class/method lookup by name, fields, method hooks   (shared with CustomMaps)
 ├─ input: DualShock 4 via the game's existing scePad handle, USB mouse via sceMouse
 ├─ camera: replace the HMD pose with the FPFC pose (yaw/pitch + position)
 ├─ pointer: drive the menu laser from the camera; trigger = R2 / left click
 ├─ presence: suppress headset-unmounted / focus-lost pauses
 └─ log: klog lines tagged [FPFC]; config in /data/beatsaber/fpfc.ini
```

**Resolve by name, not offset.** Look up `il2cpp_domain_get`, `il2cpp_class_from_name`, `il2cpp_class_get_method_from_name` and the rest in `Il2cppUserAssemblies.prx` with `sceKernelDlsym`. Then find game methods by namespace, class and method name. Hooks then survive small rebuilds, and the offline IL2CPP dump is only needed during development. Use offsets only where name lookup fails, for example for compiler-generated names. Keep them in one header tagged `2.04`.

**One shared bridge.** CustomMaps needs the same bootstrap, lookup, hooking and logging. It lives in its own repo (`goldhen-il2cpp-bridge`, working copy `../Shared/`), a git submodule of each plugin at `external/goldhen-il2cpp-bridge`, compiled into each `.prx` (see its README.md). CustomMaps should use it rather than writing its own copy.

### Chosen approach: switch on the built-in FPFC (step 3 result)

Details are in `docs/pc-fpfc.md` (PC 1.40.6 decompile) and `docs/ps4-il2cpp-findings.md` (PS4 dump). The built-in FPFC is fully compiled into the PS4 build, with method bodies:

- **`FirstPersonFlyingController`** is the whole feature: one component.
  - `OnEnable` disables both `VRController`s, the camera's `TrackedPoseDriver` and `VRCenterAdjust`, sets `stereoTargetEye = None`, sets `mouseMode = true` on the controllers, and pins them to the camera.
  - `Update` moves the rig with legacy `Input.GetKey` (W/A/S/D, Space, Ctrl) and looks with InputSystem `Mouse.current.delta`.
  - Menu clicks come from `VRController.triggerValue`, which is `Input.GetMouseButton(0)` in mouse mode. The pointer ray goes through the screen centre.
- **`FirstPersonFlyingControllerEnableHandler.InstallDependencies`** (PS4 `0x01BA5C50`) is the only thing that enables it at startup: `enabled = commandLineParserResult.Contains(BSAppInit.kFPFCOption)`.
  - The option strings are `"fpfc"` and `"-fpfc"`.
  - The handler has no `Update` on PC or PS4, so the F11 constant is unused and there's no built-in runtime toggle.
- Arguments come from `CustomizableEnvironmentCommandLineArgsProvider.GetCommandLineArgs` (PS4 `0x003D9870`). `PS4AppInit.TransitionToNextScene` also treats `fpfc` like an app restart (skips the intro / health warning).

So the plugin's core job is:

1. **Turn FPFC on.**
   - Preferred: hook `CustomizableEnvironmentCommandLineArgsProvider.GetCommandLineArgs` to return `{"fpfc"}` (`il2cpp_array_new` + `il2cpp_string_new`). That also gives the faster startup path.
   - Fallback: hook `InstallDependencies`, call the original, then call `set_flyingControllerEnabled(true)` (`0x01BA5BF0`).
   - The runtime toggle (L3+R3) flips the same property.
2. **Fake focus.** FPFC does *not* bypass focus pauses:
   - `PauseController` pauses on `inputFocusWasCapturedEvent`, `hmdUnmountedEvent` and `OnApplicationPause`, and a level starts paused unless `hasInputFocus && hasVrFocus`.
   - On PS4 the helper is `PSVRHelper`, with fields `_hasInputFocus` `0x70`, `_hasVrFocus` `0x71` and `_isMounted` `0x72`, getters, and `Update` `0x01981780`.
   - While FPFC is on: force the focus/mounted getters to true and stop the unmount/focus-captured events from firing.
3. **Feed input.** The PS4 has no keyboard, so WASD/Space/Ctrl will never be pressed.
   - Hook `Input.GetKey` (shared body with `GetKeyInt`, PS4 `0x02EC91C0`) and answer for those keys from the DS4 left stick and L1/R1.
   - For look: test whether a USB mouse drives InputSystem `Mouse.current`. If not, or for the DS4 right stick, add the look delta in a hook on `FirstPersonFlyingController.Update` / `MouseLook.LookRotation` (`0x01BA5220`).
   - Clicks: `Input.GetMouseButton(0)` (`0x02EC92B0`) for the mouse, and answer it from R2 for the DS4.
4. Scrolling and the menu button go through the platform helper (`PSVRHelper`). Map them from the DS4 later if needed.

Address convention: dump addresses are offsets from the load base of `Il2cppUserAssemblies.prx`. Even so, resolve methods by name at runtime with the il2cpp API, and keep addresses only as cross-checks. IL2CPP methods take a hidden trailing `MethodInfo*`. Some bodies are shared between methods (e.g. `GetKey`/`GetKeyInt`), so hooking one hooks both.

### Fallback: custom implementation (only if the built-in FPFC misbehaves on PS4)

- **Camera:** hook a per-frame point that runs after XR tracking is applied: the game's camera/origin `LateUpdate`, `TrackedPoseDriver`, or `Application.onBeforeRender`. Overwrite the camera's local pose there. If the XR plugin re-applies the HMD pose natively, try `XRDevice.DisableAutoXRCameraTracking(camera, true)` if it survived stripping. Failing that, hook the head-node pose reads (`InputTracking` / `InputDevices`), and as a last resort `sceVrTracker` / `PSVRXRSDKPlugin`.
- **Mouse:** `sceMouseRead`, or Unity's `Input.mousePosition` / `GetMouseButton` if the player forwards the PS4 mouse. Mouse moves the view, left click is the trigger, right click is the second trigger.
- **DualShock 4:** get the game's existing handle with `scePadGetHandle(userId, 0, 0)` and read it with `scePadReadState`. Never open a second handle. Mapping:
  - Left stick: move. Right stick: look. L1/R1: down/up.
  - R2: trigger / UI click. L2: second trigger.
  - Hold L3+R3 for 1 s: toggle FPFC.
  - Options stays with the game (pause).

  Swallow pad input the game would otherwise act on while FPFC is active. Log what the game does with the DS4 first.
- **Menu pointer:** the UI uses laser pointers from the Move controllers (on PC: `VRController`, `VRPointer`, `VRInputModule`, the platform helper / `IVRPlatformHelper`, `VRControllersInputManager`). In FPFC, pin the right controller's pose to the camera, pointing forward, and feed the trigger value in where the game reads it. Add a crosshair if the laser is hard to see.
- **Headset not worn:** the PSVR proximity sensor reports "unmounted". Find where that, or lost focus, becomes a pause (on PC: `hasInputFocus`, `inputFocusWasCaptured`, `hmdUnmounted`) and suppress it while FPFC is on. Until then, a piece of tape over the sensor works.
- **In a level:** the sabers stay on the Move controllers, so notes are missed. That's fine for CustomMaps testing, which needs to see notes, walls, lights and audio sync, and reach the end. Use the **No Fail** modifier. Auto-play is out of scope unless it turns out to be cheap.

### Test loop (agents, no human needed)

1. `docker/build.sh` → `ftp_upload bin/fpfc.prx` to `/data/GoldHEN/plugins/fpfc.prx`. `plugins.ini` already has `[CUSA12878]` + that path.
2. `app_quit CUSA12878` (only if the game is healthy, see below) → `app_launch CUSA12878`.
3. Drive it with the `pad_*` virtual DualShock 4 (once FPFC exists, also for camera and pointer).
4. `ps4_screenshot` to see the result, and **`ftp_read_text /data/beatsaber/fpfc.log`** for the plugin log.

Lessons from step 4 (2026-12-16):
- **Plugin logging goes to `/data/beatsaber/fpfc.log`, not klog.** On this retail console, neither `printf` (GoldHEN `TTYRedirect = 0`) nor `sceKernelDebugOutText` from the game process reaches the klog server. klog still shows system events such as `launchApp`, `notifyAppCrash` and GoldHEN's own lines. The file is truncated at each game start.
- **NetPad: attach first.** Run `pad_start` + `pad_attach` on the home screen *before* `klog_start` and before launching the game. When attach fails, it leaves an orphan controller that blocks the physical pad behind a "Who is using this controller?" prompt. Clearing that needs a console reboot (rest mode isn't enough). If a reboot is needed, unplug the physical controller first so the virtual one gets player 1.
- **Don't `app_quit` a crashed game.** After the first crash, `app_quit` got no reply and the console dropped off the network until rebooted. If klog shows `notifyAppCrash`, empty `plugins.ini` and ask the user instead.
- **Crash triage:** klog's crash block gives `rip` and a backtrace. Subtract the module base (`0x806c0000` for `Il2CppUserAssemblies.prx`) and look the offset up in `redux/cs/il2cpp.cs` (`// 0xSTART-0xEND` ranges). Addresses around `0x01000000` are `eboot.bin` (Unity player).
- **No PSVR → "Connect PlayStation VR" dialog (before step 5's bypass).** The game opens it repeatedly (the player imports `libSceHmdSetupDialog`), and Cancel just reopens it. The game process and the plugin still run behind it, so steps 4–5 can be tested headset-less. Anything that needs the menu needs the PSVR connected, or a native bypass (see risk 3). Since step 5 the plugin removes the dialog and the PSVR stays off; the capture card then gets the PS4 picture full-frame.

NetPad input reaches the game (step 7), so the FPFC flow is scriptable with the virtual pad. The command socket (step 11, port 9888) is quicker and exact: `ui` lists the clickable elements and `click <id|text>` clicks one, e.g. `node tools/fpfccmd.js 172.23.54.11 "click solo"`.

## Steps

1. ~~**Fix the dump.**~~ Done.
2. ✅ **Build image.** Done 2026-12-16. Pinned: toolchain `illusionyy/OpenOrbis-PS4-Toolchain` release `0.0.1.560-66f503f` (the illusion0001 repo redirects there), GoldHEN_Plugins_SDK `bcea3c7`, Ubuntu clang 18.1.3. Smoke test: GoldHEN_Plugins_Repository `plugin_template` (commit `998fe03`) builds a 53 KB `.prx`. Plugins link `$GOLDHEN_SDK/build/crtprx.o` + `libGoldHEN_Hook.a` like that template. Run `docker/build.sh [make args]`. Original spec: write `docker/Dockerfile`, mirroring the GoldHEN Plugins SDK's own CI:
   - `ubuntu:24.04` with `clang lld llvm make git curl`.
   - The **illusion0001 OpenOrbis fork**'s `toolchain.tar.gz`, with `OO_PS4_TOOLCHAIN` set.
   - **GoldHEN_Plugins_SDK** cloned at a pinned commit and `make install`ed into the toolchain.
   - The toolchain release and SDK commit pinned as build args.
   - Build command: `docker run --rm -v "D:/…/PS4:/work" -w /work/FPFCMode fpfc-build make`. It mounts the parent `PS4` folder so `../Shared/` is visible.
   - Done when the SDK's sample plugin builds.

   Don't use the official `openorbisofficial/toolchain` image: it's stuck at v0.5.1 (2020).
3. ✅ **IL2CPP dump + PC reference.** Done 2026-12-16. Result: "Chosen approach" above. Findings are in `docs/pc-fpfc.md` and `docs/ps4-il2cpp-findings.md`.
   - **PS4 dump:** Il2CppInspectorRedux 2026.2 read the unmodified `.prx` + v31 metadata. The `.prx` `e_type` is actually `0xFE18`. CodeRegistration is at `0x4000538`, MetadataRegistration at `0x418B660`. Cpp2IL 2022.1.0-pre21 failed to find CodeRegistration.
     - Output: `../Analysis/CUSA12878-2.04/il2cpp/` (`redux/cs/il2cpp.cs`, `redux/il2cpp.json`, `redux/il2cpp.h`). Its README has the regeneration commands.
     - Tools: `../Tools/`.
   - **PC decompile:** ilspycmd 11.3 at `../Tools/ilspycmd/`, run with `DOTNET_ROLL_FORWARD=Major`. Output: `../Analysis/PC-1.40.6/`.
     - Between 1.40.5 and 1.40.6, only three `Main.dll` classes differ, and none are FPFC classes. `PauseController.GetDefaultPausedState` gained the `hasVrFocus` check.
   - `../Analysis/` and `../Tools/` are outside this repo and shared with CustomMaps.
4. ✅ **Hello-world plugin.** Done 2026-12-16. `src/main.c`, `src/log.c`, and the bridge, first in `src/bridge/`, since 2026-12-16 in the shared repo (`external/goldhen-il2cpp-bridge/bridge/`). Verified on the console:

   ```
   1.185 [FPFC] loaded v1 (99b9615) into CUSA12878 02.04 pid=90
   1.933 [FPFC] module Il2CppUserAssemblies.prx handle=168 base=0x806c0000 code_size=0x3f54000 (after ~50 ms)
   1.933 [FPFC] il2cpp API resolved, 0 failed
   2.187 [FPFC] IL2CPP runtime ready after ~250 ms, domain=2b42d7fc0, thread attached
   2.189 [FPFC] FirstPersonFlyingControllerEnableHandler.InstallDependencies at 82265c50 (rva 0x1ba5c50, dump 0x1ba5c50) -> MATCH
   ```

   - **Name lookup and the offline dump agree:** runtime address − module base = dump address. (`il2cpp_get_corlib` polling turned out to be unsafe: see step 5.)
   - **The entry points need `force_align_arg_pointer`.** GoldHEN calls `plugin_load` with a misaligned stack, and with `-O2` the first aligned SSE store crashed the game (this is what took the console down).
   - **Timing:** the runtime is ready about 2.2 s into the process, so step 5's hooks must be installed right then (no sleeps) to beat `BSAppInit`.
   - **Hooking needs a RIP-relative-safe detour.** GoldHEN's `Detour` copies the first 14 bytes verbatim, which breaks IL2CPP prologues that begin with `[rip+X]` loads. Write a relocating detour in the bridge for step 5: trampoline within ±2 GB of the target, with disp32 / rel32 fix-ups via HDE64.
5. ✅ **Turn on the built-in FPFC.** Done 2026-12-16, with the PSVR connected (not worn). `src/fpfc.c` + the relocating detour `bridge/hook.c` in the shared repo (host test: its `tests/host/run.sh`, run in the build image against real prologues from the PRX). Verified on the console:

   ```
    2.365 [FPFC] IL2CPP runtime ready (il2cpp_init returned), corlib=210b0b1b8
    2.383 [FPFC] FPFC hooks installed, 0 failed
   21.312 [FPFC] FirstPersonFlyingControllerEnableHandler.InstallDependencies(2c1e1da50): flyingControllerEnabled=0
   21.312 [FPFC]   FPFC flag didn't take, forcing flyingControllerEnabled = true
   21.313 [FPFC] FirstPersonFlyingController.OnEnable(2c1dc77e0): FPFC is turning on
   ```

   - **The handler exists on PS4** and `InstallDependencies` runs about 21 s after launch. The game then reaches the health warning and keeps running.
   - **Hook `BGLib.DotnetExtension.CommandLine.CommandLineParser.GetCommandLineArgs`, not the provider.** The first try hooked `CustomizableEnvironmentCommandLineArgsProvider.GetCommandLineArgs`, which PS4 never calls. The parser's own `GetCommandLineArgs` (0x3E0140, used by `ParseEnvironmentCommandLine`) is called ~8.8 s in with one empty arg; appending `"fpfc"` turns FPFC on through the game's own logic, skips the health warning, and the game goes straight to the main menu. The `InstallDependencies` wrapper stays as a fallback (forces the flag if it's still off).
   - **On PS4, `fpfc` also skips the headset requirement.** `PSVRDeviceManager.Init` sets `_debugSkipHmdRequirement = Contains("fpfc") || Contains("-fpfc")`; the flag is read in `OnDeviceEvent` and in the VR-setup state machines that open the "Connect PlayStation VR" dialog.
   - **Hook `il2cpp_init`, don't poll `il2cpp_get_corlib`.** corlib becomes non-null *during* `il2cpp_init`, and calling `domain_get`/`thread_attach` then crashed the game. The bridge (`bridge_start`) now hooks `il2cpp_init` / `il2cpp_init_utf16` and runs the ready callback on the game's main thread right after init returns, before any managed code.
   - **Value-type parameters larger than 16 bytes are passed on the stack.** `InstallDependencies` takes `CommandLineParserResult` (a 24-byte struct) by value. Declaring it as a pointer in the hook shifted every later argument and handed the original a garbage struct. Zenject's install then failed quietly and the game crashed later in `HMUI.HierarchyManager.Start` (null `_gameScenesManager`). Check every hooked signature in `il2cpp.cs` for structs.
   - **FPFC alone isn't enough on PSVR: switch to 2D mode.** FPFC fixes the camera, but XR keeps running, so PSVR reprojection warped every other frame by the headset motion; on the TV the image shifted and snapped back. After `OnEnable` the plugin now calls `XRGeneralSettings.Instance.Manager.activeLoader` (`UnityEngine.PS4.XR.PSVRLoader`) `.DisableVRAndEnable2DReprojection()`. Verified by Siggi: moving the headset no longer moves the TV image, and the headset shows the PS4's theater-mode screen. `EnableVRAndDisable2DReprojection` is hooked to log if the game ever switches VR back on.
   - **No headset needed (requirement from Siggi, 2026-12-16: the game must run without the PSVR at all).** With "fpfc" set, `PSVRDeviceManager.SetupHmdDeviceAsync` (HMLib.dll, global namespace) still shows the system "Connect PlayStation VR" dialog once, but carries on after `UserCanceled` instead of looping. `ShowSetupDialog` subscribes to `HmdSetupDialog.onHmdSetupDialogCompleted` and calls the engine icall `UnityEngine.PS4.VR.HmdSetupDialog::OpenAsyncNative(System.Int32,System.Boolean)` *inlined*: the managed `OpenAsync`/`Open` wrappers are never called (verified with log-only hooks). The plugin replaces that icall with `il2cpp_add_internal_call` right after `il2cpp_init` (before the game resolves it). The replacement opens nothing, and the next `PSVRDeviceManager.Tick` calls `HmdSetupDialog.FireHmdSetupDialogCompleted(Finished, UserCanceled)`. Verified with the PSVR powered off: no dialog, main menu ~25 s after launch. With no PSVR, XR has no active loader, so the 2D switch has nothing to do.
   - **IL2CPP inlines engine calls.** A C# call to a `[FreeFunction]`/extern engine method can compile to `il2cpp_resolve_icall("Class::Method(args)")` + `call rax` inside the caller, skipping the managed wrapper. Hook those with `il2cpp_add_internal_call` (overwrites the entry), not by hooking the wrapper. Find the name: the `lea rdi, [rip+X]` before the resolve call points at the string in the PRX (file offset = address + 0x4000).
   - **Re-apply FPFC's camera settings after the 2D switch.** While XR was on, Unity kept the camera stereo (`stereoTargetEye` Both, headset FOV 100.1°) even though FPFC's `OnEnable` had asked for mono at `_cameraFov` (70°). The plugin now sets `stereoTargetEye = None`, `fieldOfView = _cameraFov` and calls `ResetAspect()` after the switch. The camera then renders the full 1920×1080 `Screen`.
   - **The black border around the TV picture is added after the game.** The GoldHEN stats overlay, drawn on the game's frame, is shrunk inside the border too, so the finished frame is scaled down by the PS4 system or the PSVR processor unit (the capture card sits after the processor unit). Not fixable in the plugin; screenshots just have a border.
6. ✅ **Presence.** Done 2026-12-16, no code needed. With the PSVR powered off, a level (Legend, Expert) started unpaused and played on its own: it failed by itself about 5 s in and showed the "Level Failed" results with Restart / Continue. Nothing paused for lack of a headset or focus. (Planned fix, if it's ever needed with a PSVR connected: hook the `PSVRHelper` focus/mounted getters, `_hasInputFocus` 0x70, `_hasVrFocus` 0x71, `_isMounted` 0x72.)
7. ✅ **Input.** Done 2026-12-16. `src/input.c` reads the first pad of the initial user (`scePadGetHandle` + `scePadReadState`, once per frame from `MouseLook.LookRotation`). Mapping, verified on the console with NetPad (virtual pad):

   | DS4 | Does | How |
   |---|---|---|
   | Left stick | Move | icall `Input::GetKeyInt`: W/A/S/D |
   | R1 / L1 | Up / down | icall `Input::GetKeyInt`: Space / LeftControl |
   | Right stick | Look | Added to `MouseLook`'s target rotations (120°/s) before the original runs |
   | R2 | Click | icall `Input::GetMouseButton(0)` (`VRController.triggerValue` reads it in mouse mode) |
   | D-pad up/down, mouse wheel | Scroll | `PSVRHelper.GetAnyJoystickMaxAxis` |
   | Options | Pause / continue (step 10) | `PSVRHelper.GetMenuButton` / `GetMenuButtonDown` |
   | Square, Cross | Pause / continue | Native: `PSVRHelper` already reads them as the menu button |
   | Circle (paused) | Restart | icall `Input::GetKeyDownInt`: R |
   | Triangle (paused) | Back to the menu | icall `Input::GetKeyDownInt`: M |

   - **`Input.GetKey` / `GetMouseButton` are inlined icalls**, like the PSVR dialog in step 5: hooking the managed wrappers did nothing. The plugin swaps `UnityEngine.Input::GetKeyInt(UnityEngine.KeyCode)` and `UnityEngine.Input::GetMouseButton(System.Int32)` with `il2cpp_add_internal_call`; the replacements call Unity's original first, so a USB mouse and keyboard still work.
   - **Scroll lists scroll from `GetAnyJoystickMaxAxis`, not the thumbstick.** `HMUI.ScrollView` polls `IVRPlatformHelper.GetAnyJoystickMaxAxis()` while the pointer hovers it; `PSVRHelper`'s returns zero. `VRController.thumbstick` / `GetThumbstickValue` is called every frame but only feeds `VRInputModule`'s `scrollDelta`, which the lists ignore. `PSVRHelper` is the only `IVRPlatformHelper` called on PS4.
   - A USB mouse works with no plugin help (reported by Siggi): Unity's `Mouse.current` sees the PS4 mouse.
   - ✅ **Mouse wheel scrolls lists, as on PC** (verified by Siggi). On PC, `DevicelessVRHelper.GetAnyJoystickMaxAxis` returns `Input.GetAxis("Mouse ScrollWheel")` on both axes. PS4 has no `GetAxis` icall, so the same hook adds `Input.mouseScrollDelta` (icall `UnityEngine.Input::get_mouseScrollDelta_Injected(UnityEngine.Vector2&)`, 1.0 per notch) × 0.1, the axis's default sensitivity. Only while FPFC is on.
   - **NetPad input reaches the plugin** once it is the only controller on the profile. After a failed attach and a `pad_stop`/`pad_start`, the profile showed two controllers and the plugin read the dead one (sticks stuck at 128). A console restart cleared it. The plugin only reads pad 0 of the initial user; it doesn't pick between several controllers.
8. ✅ **Menu pointer + click.** Done 2026-12-16. An agent with the virtual pad went Solo → song (D-pad scroll, R2) → Play, aiming with the right stick: the pointer is the centre of the screen. Aiming from screenshots: at 640 px wide, the focal length is about 259 px, so a target `dx` px off centre is `atan(dx/259)` away, and full stick turns 120°/s.
9. ✅ **Config.** Done 2026-12-16. `src/config.c` reads `/data/beatsaber/fpfc.ini` at plugin load (sample: `fpfc.ini` in the repo): `enabled` (on / off / auto, default auto), `look_speed` (120°/s), `move_speed` (multiplier on `_moveSensitivity`, which is 3.0), `invert_y`. Unknown keys and bad values are logged and ignored. **The test console has `enabled = on`** so agents launch straight to the menu.
   - **No in-game toggle (dropped, Siggi's call).** The PC game has none either: `FirstPersonFlyingControllerEnableHandler` declares `kKeyToToggleFPFC = F11` but never reads it, and sets FPFC once from the `fpfc` option. Without a headset, turning FPFC off would leave no usable view.
   - **`auto`** (Siggi's design): the plugin leaves the "Connect PlayStation VR" dialog alone. `SetupHmdDeviceAsync` reopens it on `UserCanceled` unless `PSVRDeviceManager._debugSkipHmdRequirement` (0x4A) is set. The plugin hooks the managed `HmdSetupDialog.FireHmdSetupDialogCompleted` (Unity calls it with the result), and on `UserCanceled` sets that flag (the manager comes from the `Tick` hook) and turns FPFC on before the game's handler runs. The second `GetCommandLineArgs` call comes after the dialog, so "fpfc" still gets appended and the health warning is skipped. All the FPFC and input hooks are installed at launch either way, and do nothing until FPFC is on.
   - Verified with the PSVR off: `on` → menu with no input; `auto` → real dialog, Circle, menu in FPFC; `off` → no hooks, and the dialog reopens after Circle (stock behaviour). `auto` with the PSVR connected and on (verified 2026-12-16): no "Connect PlayStation VR" dialog, the system VR health warning, `HmdSetupDialog completed: status 3, result 0`, FPFC stays off (`flyingControllerEnabled=0`, no "fpfc" argument) and the game runs in normal VR with the controller laser pointer.
10. ✅ **In level.** Done 2026-12-16, all driven by the virtual pad and the command socket with the PSVR off: start a level, pause, continue, restart, back to the menu, play to the end (Level Cleared), results → Continue.
   - **No FPFC control in a level, as on PC.** `MouseLook.LookRotation` doesn't run there; the camera is `LocalPlayerGameCore/Origin/VRGameCore/MainCamera`. So the pad is now read and the command socket run from `PSVRDeviceManager.Tick` (every frame, every scene), not from `LookRotation`.
   - **The level camera was in front of the pause menu** (Siggi spotted it from the oversized resume circle). With no headset it sits at (−0.35, 1.35, 2.24); the pause menu is ~2 m ahead of the player's spot (z ≈ 1.95), so 0.3 m behind the camera. The plugin moves each new `MainCamera` once to the player's head (0, 1.7, 0), where the menu's FPFC camera starts; nothing resets it. Notes, HUD and the pause menu then look as they do for a VR player. Only a camera named `MainCamera` is moved, never `MenuMainCamera`.
   - **Pause had no button.** PC pauses from the VR controllers' menu buttons only (no key). On PS4 `PSVRHelper.GetMenuButton(Down)` reads `Input.GetButton` on two Input Manager names, which turn out to include the DS4's **Square and Cross** (Siggi remembered Move face buttons); Circle and Triangle don't pause. The plugin adds **Options**. Paused, the menu button continues.
   - **Paused keys.** `PauseMenuManager.Update` has PC keyboard shortcuts (in the PS4 build too, via the inlined `GetKeyDownInt` icall): R restart, M menu, C continue. The plugin replaces that icall: **Circle** = R, **Triangle** = M. (Square was tried first for restart but is a native menu button, so it continued instead.)
   - **Command socket:** `menu` (pause / continue) and `key <k>` (one frame of `GetKeyDown`: `key r` / `key m` / `key c` when paused) work in any scene; `click` needs the FPFC look control, so menus only. `ui` reports `camera`, `camera_pos` and `camera_path`, and each element's `world` position. `camera x y z` moves the current camera (debug).
   - Testing changed and restored the player's modifiers (No Fail on for the runs, then off; all toggles off at the end). The runs are recorded as plays of Breezer (Expert) on the profile.
11. ✅ **Command socket: list and click the UI.** Done 2026-12-16. TCP port **9888** on the PS4, one command per line, one-line JSON reply (`src/cmd.c`, `src/ui.c`; client `tools/fpfccmd.js`):

   | Command | Does |
   |---|---|
   | `ui` | Lists the visible clickable elements: id, label (TextMeshPro text below it, rich-text tags removed), GameObject name, component type(s), path (3 parents), interactable, CanvasGroup alpha, on-screen flag, screen position (1920×1080, top-left origin), layer, and `on` for toggles. Ids stay valid until the next `ui`. |
   | `click <id>` | Aims the FPFC camera at that element (the pointer is the screen centre), lets the pointer hover it, then holds the left mouse button for 3 frames through the `GetMouseButton` icall: the same path as R2 or a mouse. Replies with the element afterwards (toggles show their new state). |
   | `click <text>` | Lists afresh and clicks the first interactable element whose label or name matches: exact first, then substring, case-insensitive. A number is always an id. |
   | `ping` | |

   - **Clickable** = what the EventSystem would click: a MonoBehaviour implementing `IPointerClickHandler`, or `IPointerDownHandler` on a `Selectable` / `HMUI.Interactable` (sliders, scrollbars). A bare `Selectable` is skipped. Several handlers on one GameObject are one entry.
   - **Visible** (Siggi: no raycasts): active and enabled in the hierarchy, its `Canvas` enabled, the combined alpha of the enabled `CanvasGroup`s above it over 0, and its centre not clipped by an enabled `RectMask2D` / `Mask` above it. Clipping matters: the level-pack grid and scrolled lists hide off-view rows that way (without it, ~30 hidden pack cells were listed). Elements can still be off screen (`on_screen: false`) or behind another panel.
   - **HMUI canvases are curved.** `CurvedCanvasSettings` (on the canvas or its root canvas, radius at 0xA4) bends the flat canvas onto a cylinder, `(sin(x/R)·R, y, cos(x/R)·R − R)` in canvas space, and `VRGraphicRaycaster` hits the curve. The first version aimed at the flat position: right near a panel's middle, wrong at the sides, so `click no fail` toggled **1 Life** instead (saved in the player's settings; turned off again). Positions and aiming use the curved point; clipping uses the flat one.
   - **Runs from `PSVRDeviceManager.Tick`**, on the main thread, every frame in every scene. `MouseLook.LookRotation` (the FPFC look control) runs only in menus, so in gameplay `ui` lists with `Camera.main` and `click` returns an error. Mid-level the only element is the HUD song-progress slider.
   - Verified: main menu (7 elements), `click solo` → Solo screen (38), `click breezer` (pointer lands on screen centre), `click play` → level; results screen (Restart, Continue); `click no fail` / `click 1 life` toggle the right modifier.
   - Pack cells (`AnnotatedBeatmapLevelCollectionCell`) and icon buttons have no text, so their label is empty; tell them apart by path, position or order.
## Repo layout

```
FPFCMode/
  PLAN.md
  Makefile          OpenOrbis / GoldHEN SDK build (runs inside the Docker image)
  docker/           build.sh wrapper (the Dockerfile is in the shared submodule)
  external/goldhen-il2cpp-bridge/   submodule: the shared repo (below)
  fpfc.ini          sample settings (deploy to /data/beatsaber/fpfc.ini)
  src/  include/    plugin sources
  tools/            only what the ps4 MCP doesn't cover (fpfccmd.js: command socket client)
  docs/             hooked methods and findings, per game version
../Shared/         working copy of the shared repo (goldhen-il2cpp-bridge), also used by CustomMaps:
                   IL2CPP bridge + detour (bridge/), Dockerfile, hook host test (tests/host/run.sh).
                   The Makefile builds bridge/*.c from the submodule; docker/build.sh SHARED=../Shared
                   builds against the working copy. The plugin log's version string includes its commit.
```

## Risks and open questions

1. ~~**Dump tools vs the PS4 PRX.**~~ Resolved: Il2CppInspectorRedux dumped the PRX (step 3). Earlier text: They may need header patching or manual registration addresses. The runtime dumper is the fallback.
2. ~~**Native pose application.**~~ Not an issue: with the `fpfc` option the game's own FPFC drives the camera, and in levels nothing resets the camera. If the PSVR XR plugin sets the camera pose below the managed layer, managed hooks won't be enough. Then hook `PSVRXRSDKPlugin.prx` or the `sceVrTracker` / `sceHmd` pose reads (e.g. `sceVrTrackerGetResult`). That's more invasive, but it doesn't depend on the game's code.
3. **PSVR connected but not worn** is the target setup. Without the PSVR attached, the game loops on the system "Connect PlayStation VR" dialog (confirmed in step 4). Bypassing that would mean hooking the native `sceHmd*` / `sceHmdSetupDialog*` imports in `eboot.bin` (GoldHEN can hook imports) to report a connected headset. It's doable, but there would be no tracking data behind it, and it's a separate piece of work. Resolved in step 5: the game must run without the PSVR, and it does (the `fpfc` option + replacing the setup-dialog icall; see step 5). No `sceHmd*` import hooks were needed.
4. ~~**Pad conflicts.**~~ Resolved. Seen once: Square is a native pause button, so it can't be restart (step 10). Otherwise the game only reads the pad through `PSVRHelper`. The game or system may already react to some buttons. Choose mappings that don't collide, and swallow input while FPFC is active.
5. ~~**NetPad visibility.**~~ Resolved: the plugin reads NetPad input (step 7). Earlier text: If the game doesn't see the virtual pad through `scePadReadState`, agent-driven testing needs the command socket instead.
6. ~~**Plugin load timing.**~~ Resolved: the bridge hooks `il2cpp_init` and runs the plugin's setup when it returns (step 4). Earlier text: GoldHEN loads plugins early, so wait for the IL2CPP module and for `il2cpp_init` to finish.
7. ~~**GoldHEN 2.4b18.10**~~ Resolved: the plugin loads on it (step 4). Earlier text: isn't a GitHub release. Any plugin built against the current 2.4-series SDK should load, but check that with the hello-world plugin.

## Tools (Windows side)

| Need | Tool | Notes |
|---|---|---|
| IL2CPP dump | ✅ **Il2CppInspectorRedux 2026.2** in `../Tools/` | Cpp2IL pre21 is also there but failed on this PRX |
| PC reference | ✅ **ilspycmd 11.3** in `../Tools/ilspycmd/` | Run with `DOTNET_ROLL_FORWARD=Major` |

The OpenOrbis toolchain and the GoldHEN SDK live in the Docker image, so nothing else is needed on Windows. CustomMaps uses the same image and tools.
