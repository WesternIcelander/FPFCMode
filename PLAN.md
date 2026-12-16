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
| Build environment | ✅ Docker Desktop 28.5 (Hyper-V backend). ✅ Build image `ps4-goldhen-build` (`docker/Dockerfile`, wrapper `docker/build.sh`) builds GoldHEN's plugin template |
| Console access | ✅ `ps4` MCP server: FTP, klog, screenshots and console status checked and working. ⬜ App launch, package install and the virtual pad not tried yet |
| IL2CPP dump | ⬜ Not started |
| Plugin code | ⬜ Not started |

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

**One shared bridge.** CustomMaps needs the same bootstrap, lookup, hooking and logging. Put it in `../Shared/il2cpp-bridge/` as a static library linked into both `.prx` files. Agree on this with the CustomMaps agent before either side writes its own copy.

### Check first: the built-in FPFC

PC Beat Saber has its own FPFC. In 1.40.6 it is in `Main.dll` (`FirstPersonFlyingController`, `FirstPersonFlyingControllerEnableHandler`, `FpfcData`, `kKeyToToggleFPFC`), `GameInit.dll` (`_launchingWithFPFCEnabled`, `kFPFCOption`) and `BeatSaber.Init.dll` (`kFPFCOption`). **The PS4 metadata contains all of these names too** (checked 2026-12-16 with a string search of `global-metadata.dat`), so the classes survived. Their method bodies may still be stripped; the IL2CPP dump will show. If they are intact, the plugin may only need to:

1. Force the argument check to true, or call the setup it triggers.
2. Fill PS4 gaps, such as mouse and DS4 input instead of a keyboard.

Confirm the method bodies in step 3 before building anything custom. Likely entry points: hook the code that reads `_launchingWithFPFCEnabled` / `kFPFCOption` so it returns true, and check whether `kKeyToToggleFPFC` (a keyboard key) can be fed from the mouse or DS4.

### Custom implementation (if the shortcut doesn't pan out)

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

1. Build in Docker → `ftp_upload` the `.prx` to `/data/GoldHEN/plugins/` and register it in `plugins.ini`.
2. `klog_start` → `app_launch CUSA12878`.
3. Drive it with the `pad_*` virtual DualShock 4 (once FPFC exists, also for camera and pointer).
4. `ps4_screenshot` to see the result, and `klog_read grep=FPFC` for logs.

Step 7 must check that the game's `scePadReadState` sees NetPad input. If it does, the whole FPFC flow is scriptable. A command socket in the plugin (`start-level <id> <difficulty>`, etc.) then becomes optional.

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
3. **IL2CPP dump + PC reference.**
   - Run **Il2CppInspectorRedux** or **Cpp2IL** on the patch `Il2cppUserAssemblies.prx` + metadata v31. Stock Il2CppDumper doesn't fully support v31.
     - If the tools reject the SCE ELF: patch `e_type` to `ET_DYN` in a copy, or give them the registration addresses found in Ghidra.
     - If that also fails, use the runtime dumper from step 4.
   - Decompile the local PC installs (see Environment) with ILSpy. Start with `Main.dll`, `GameInit.dll` and `BeatSaber.Init.dll`.
   - Map out, and check against the PS4 dump: the FPFC path, the controller input / platform helper path, the unmount pause, and `VRInputModule`.
   - Record what exists and what was stripped in `docs/`.
4. **Hello-world plugin** (in the shared bridge; this is also CustomMaps' HANDOFF step 5).
   - `module_start` spawns a thread that waits for the IL2CPP module and `il2cpp_init`, resolves `il2cpp_*`, and logs one resolved method to klog.
   - Optionally, also dump all classes and methods to `/data/beatsaber/il2cpp-dump.txt` as the runtime-dumper fallback.
5. **Hook one method** by name (e.g. the main menu's `DidActivate`) and log each call. This proves the GoldHEN `HOOK_INIT`/`HOOK` detours work.
6. **Presence:** no pause with the headset on the desk.
7. **Camera:** mouse and right-stick look, left-stick move. Check with a screenshot that the HMD pose no longer moves the view. Check that NetPad input reaches the plugin.
8. **Menu pointer + click:** Solo → level pack → level → Play, using only the mouse or DS4, and also driven by an agent with the virtual pad.
9. **Toggle + config:** L3+R3 toggle, and `fpfc.ini` with `enabled_on_start`, `look_sensitivity`, `move_speed`, `invert_y`, `mouse`.
10. **In level:** FPFC camera in gameplay. Check that the pause menu, level end and results all still work.
11. **Extras:** crosshair, and optionally the command socket (see "Test loop").

## Repo layout

```
FPFCMode/
  PLAN.md
  Makefile          OpenOrbis / GoldHEN SDK build (runs inside the Docker image)
  docker/           Dockerfile (+ build.ps1 / build.sh wrappers)
  src/  include/    plugin sources
  tools/            only what the ps4 MCP doesn't cover
  docs/             hooked methods and findings, per game version
../Shared/il2cpp-bridge/   shared with CustomMaps
```

## Risks and open questions

1. **Dump tools vs the PS4 PRX.** They may need header patching or manual registration addresses. The runtime dumper is the fallback.
2. **Native pose application.** If the PSVR XR plugin sets the camera pose below the managed layer, managed hooks won't be enough. Then hook `PSVRXRSDKPlugin.prx` or the `sceVrTracker` / `sceHmd` pose reads (e.g. `sceVrTrackerGetResult`). That's more invasive, but it doesn't depend on the game's code.
3. **PSVR connected but not worn** is the target setup. Running without the PSVR attached at all is a non-goal unless it comes for free.
4. **Pad conflicts.** The game or system may already react to some buttons. Choose mappings that don't collide, and swallow input while FPFC is active.
5. **NetPad visibility.** If the game doesn't see the virtual pad through `scePadReadState`, agent-driven testing needs the command socket instead.
6. **Plugin load timing.** GoldHEN loads plugins early, so wait for the IL2CPP module and for `il2cpp_init` to finish.
7. **GoldHEN 2.4b18.10** isn't a GitHub release. Any plugin built against the current 2.4-series SDK should load, but check that with the hello-world plugin.

## Tools still to install (Windows side)

| Need | Tool | Notes |
|---|---|---|
| IL2CPP dump | **Il2CppInspectorRedux** and/or **Cpp2IL** | .NET is already installed |
| Disassembler | **Ghidra** + a PS4 loader (e.g. GhidraOrbis) | Java 25 is installed (Ghidra 11.x needs JDK 21+). For native XR paths and fallback addresses |
| PC reference | **ILSpy** (`dotnet tool install -g ilspycmd`, or the GUI) | PC 1.40.5 and 1.40.6 are already installed (see Environment), so DepotDownloader isn't needed |

The OpenOrbis toolchain and the GoldHEN SDK live in the Docker image, so nothing else is needed on Windows. CustomMaps uses the same image and tools.
