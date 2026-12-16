# FPFC in PC Beat Saber 1.40.6 (reference for the PS4 port)

Source: vanilla PC 1.40.6 `Beat Saber_Data\Managed`, decompiled with ilspycmd 11.3
into `..\Analysis\PC-1.40.6\<assembly>\` (outside this repo). Classes are in the
global namespace unless a namespace is shown. **[V]** = read in the decompiled
code. **[I]** = inferred (for example scene wiring, which is in compressed
Addressables bundles and not in code).

## TL;DR: how to turn FPFC on

FPFC is a single MonoBehaviour, `FirstPersonFlyingController`, already present in
the player rig. Enabling the component is the whole feature. Its `OnEnable`
does the mode switch and `OnDisable` reverts it. Only one place enables it at
startup:

```csharp
// Main.dll, FirstPersonFlyingControllerEnableHandler.InstallDependencies  [V]
[Inject]
public void InstallDependencies(CommandLineParserResult commandLineParserResult) {
    _commandLineParserResult = commandLineParserResult;
    flyingControllerEnabled = commandLineParserResult.Contains(BSAppInit.kFPFCOption); // -> _flyingController.enabled
}
```

Options for a plugin, from smallest to largest:

1. **Hook `FirstPersonFlyingControllerEnableHandler.InstallDependencies`**: call
   the original, then set `_flyingController.enabled = true`. This affects only
   FPFC. It runs once per scene context that contains the handler.
2. **Make the parser report `fpfc`**: for example, hook
   `BGLib.DotnetExtension.CommandLine.CommandLineParserResult.Contains(ArgumentOption)`
   to return true for `BSAppInit.kFPFCOption`, or append `"fpfc"` to the result of
   `BGLib.DotnetExtension.CommandLine.CommandLineParser.GetCommandLineArgs()` /
   `System.Environment.GetCommandLineArgs()`. This has the same effect as `-fpfc`
   on PC, including the init-scene side effects below (skips the health warning
   and sets the sensitivity flag).
3. A direct runtime alternative is `Object.FindObjectOfType<FirstPersonFlyingController>().enabled = true`.
   `InputActions.ToggleAutopilot` does the same thing [V].

## 1. Launch argument and how it flows [V]

`BeatSaber.Init.BSAppInit` (BeatSaber.Init.dll):

```csharp
public static readonly ArgumentOption kFPFCOption = new ArgumentOption(
    "First person flying controller",
    "When enabled allows you to control the game by using WASD and mouse.",
    ArgumentType.Boolean, "fpfc", "-fpfc");          // identifiers: "fpfc" and "-fpfc"
```

- `BSAppInit.PreloadAsync`:
  `commandLineArguments = CommandLineParser.ParseCommandLine(CustomizableEnvironmentCommandLineArgsProvider.GetCommandLineArgs(), kProgramArgumentOptions)`.
- `BGLib.AppFlow.Initialization.CustomizableEnvironmentCommandLineArgsProvider.GetCommandLineArgs()`
  returns `CommandLineParser.GetCommandLineArgs()`, which is
  `Environment.GetCommandLineArgs()`. If that returns exactly one element and it
  contains `,`, the element is split on `,`. `ParseCommandLine` treats `args[0]` as
  the application path only if `File.Exists(args[0])`. Identifiers must match
  exactly, and unknown args go to `unexpectedArguments`.
- `BSAppInit.InstallBindings`:
  `Container.Bind<CommandLineParserResult>().FromInstance(commandLineArguments).AsSingle()`.
  The parsed result is a project-wide DI singleton (a struct;
  `Contains(option)` is `_parsed.ContainsKey(option)`).

Every place that branches on `kFPFCOption`:

| Where | Effect |
|---|---|
| `FirstPersonFlyingControllerEnableHandler.InstallDependencies` (Main) | Enables or disables the FPFC component. **This is the only gameplay or menu effect.** |
| `PCAppInit.TransitionToNextScene` (GameInit) | When fpfc or editor is set, it does not show the "missing OpenXR runtime" error. When fpfc is set, it sets `playerData.desiredSensitivityFlag = Explicit` if that is `Unknown`, and passes `goStraightToMenu = true`, which skips the health warning and goes to shader warm-up, then the menu. |
| `PS4AppInit.TransitionToNextScene` (GameInit, PC stub) | `flag = AppRestart \| Contains(kFPFCOption)`, then `TransitionToNextScene(flag, false, false)`. The flag only skips the health warning. |
| `PS5AppInit.TransitionToNextScene` (GameInit) | `_launchingWithFPFCEnabled = Contains(kFPFCOption)`, then the same sensitivity flag and go-straight-to-menu as on PC. `_launchingWithFPFCEnabled` is only a local field of `PS5AppInit` and is **not** bound into DI. |

`DefaultScenesTransitionsFromInit.TransitionToNextScene(bool goStraightToMenu, ...)`:
when `goStraightToMenu` is true it goes to shader warm-up, then the main menu.
Otherwise it goes through the HealthWarning scene.

Nothing else (installers, XR loader, platform-helper selection) looks at the flag.
**FPFC does not stop XR and does not change which `IVRPlatformHelper` is bound.**

`kKeyToToggleFPFC`: `public const KeyCode kKeyToToggleFPFC = KeyCode.F11;` in
`FirstPersonFlyingControllerEnableHandler`. It is **unused** in 1.40.6. No `Update`
reads it in any decompiled assembly, so FPFC cannot be toggled at runtime with
F11.

## 2. What `FirstPersonFlyingController` does [V]

Serialized refs: `_transform` (rig root that gets moved, which is the
`VRCenterAdjust` transform), `_camera` (main camera), `_centerAdjust`,
`_controller0/1` (`VRController`), `_controllerModels`, `_trackedPoseDriver`
(`UnityEngine.SpatialTracking.TrackedPoseDriver` on the camera), and
`_mouseLook` (`MouseLook`). `_moveSensitivity = 0.1f` and `_cameraFov = 90f` are
serialized defaults; the scene values may differ. `Inject(...)` is used only by the
beatmap editor (`BeatmapEditor3D.BeatmapEditorGameplayFpfcInit`). In menu and
game scenes the refs are serialized in the scene [I].

`OnEnable`:
```csharp
_controller0.enabled = false; _controller1.enabled = false;   // VRController.Update stops (no tracking poses)
_camera.stereoTargetEye = StereoTargetEyeMask.None;           // render mono to the screen
_camera.fieldOfView = _cameraFov; _camera.ResetAspect();
_centerAdjust.enabled = false;                                // no room-center offset
_transform.position = new Vector3(0f, 1.7f, 0f); _transform.rotation = Quaternion.identity;
if (_trackedPoseDriver != null) _trackedPoseDriver.enabled = false;  // HMD no longer drives the camera
foreach (go in _controllerModels) go.SetActive(false);        // hides controller/saber models
_mouseLook.SetCursorLock(true);
_controller0.mouseMode = true; _controller1.mouseMode = true;
```
`OnDisable` restores all of these. The rig goes back to the origin and
`mouseMode` is set to false.

`Update` (skipped if `_overrideDisableMovement`, which is editor-only):
```csharp
_mouseLook.LookRotation(_transform, _cameraTransform);          // yaw on rig, pitch on camera
_controller0.transform.SetPositionAndRotation(_cameraTransform.position, _cameraTransform.rotation);
_controller1.transform.SetPositionAndRotation(_cameraTransform.position, _cameraTransform.rotation);
// legacy UnityEngine.Input:
//   W/S = +/- camera.forward, D/A = +/- camera.right,
//   Space = +camera.up, LeftControl/RightControl = -camera.up
position += (fwd + right + up) * (_moveSensitivity * Time.deltaTime);
_transform.position = position;
```
Within each axis the last key checked wins: S overrides W, A overrides D, and
Ctrl overrides Space.

`MouseLook` (Main) uses the **new Input System** for look and cursor:
- `LookRotation`: if `_cursorIsLocked`, it reads
  `Mouse.current?.delta.ReadValue()`, multiplies by `_xSensitivity` and
  `_ySensitivity` (both 2), applies yaw to the character (rig) and pitch to the
  camera, clamps pitch to ±90°, and has optional smoothing. Then it calls
  `UpdateCursorLock()`.
- `InternalLockUpdate`: `Keyboard.current.escapeKey.wasReleasedThisFrame` unlocks.
  `Mouse.current.leftButton.wasReleasedThisFrame` re-locks. It sets
  `Cursor.lockState` to Locked or None and `Cursor.visible = !locked`.
  `SetCursorLock(false)` forces the cursor to None and visible.

So FPFC uses **both input backends**: legacy `Input.GetKey` for WASD, Space and Ctrl,
and legacy `Input.GetMouseButton(0)` for click (see section 4). It uses the
InputSystem `Mouse.current.delta` and `Keyboard.current.escapeKey` for look and
cursor lock. On PS4, check that both backends exist and that a USB mouse shows up
as `Mouse.current` and in legacy `Input`.

## 3. What gets toggled on and off [V]

The enable handler only sets `_flyingController.enabled`. All of the switching
is in `FirstPersonFlyingController.OnEnable/OnDisable` (above):
- **VR tracking / camera**: `TrackedPoseDriver` is disabled,
  `stereoTargetEye = None`, FOV is set to 90, and `VRCenterAdjust` is disabled. XR
  itself is **not** stopped. `VRPlatformUtils.StopXR` exists but nothing calls it
  for FPFC.
- **Controllers**: the `VRController` components are disabled, so they no
  longer poll `IVRPlatformHelper.GetNodePose`. FPFC moves their transforms to the
  camera every frame. `mouseMode = true`. The controller GameObjects
  (`_controllerModels`) are set inactive in `OnEnable`, but see the note below.
- **`VRController.mouseMode` setter** (HMLib): when it is true, the setter resets
  `_viewAnchorTransform` to local zero and identity, which removes the
  per-platform grip/aim offset. The pointer ray then starts at the camera and
  points straight along camera forward, through the screen centre.
- **`DeactivateVRControllersOnFocusCapture.UpdateVRControllerActiveState`**
  (HMLib, runs in `LateUpdate`):
  `active = (_vrPlatformHelper.hasInputFocus & poseValid) || vRController.mouseMode;`
  In mouse mode the controller GameObjects are forced **active** again every
  frame, whatever the focus or tracking state. This overrides the
  `SetActive(false)` in `OnEnable` where this component is present [I: present
  in the menu and game rigs]. It matters because `VRPointer` and `VRInputModule`
  require `lastSelectedVrController.active`.
- No VR-input-module or XR-settings changes. `VRInputModule.useMouseForPressInput`
  exists but nothing sets it.

## 4. Menu UI interaction in FPFC [V]

The pointer is the **VRController pinned to the camera**, not a screen-space
mouse cursor:
- `VRUIControls.VRInputModule.GetMousePointerEventData`: it raycasts from
  `lastSelectedVrController.viewAnchorTransform` (position and forward). In mouse
  mode that is the camera pose, so you aim with mouse-look and the hit point is
  the screen centre. The laser pointer and cursor (`VRUIControls.VRPointer`) are
  parented to `viewAnchorTransform`.
- **Click**: `VRInputModule` turns `lastSelectedVrController.triggerValue` into
  Press and Release events with a 0.9 threshold. `VRController.triggerValue`:
  ```csharp
  if (!_mouseMode) return _vrPlatformHelper.GetTriggerValue(_node);
  return Input.GetMouseButton(0) ? 1f : 0f;   // legacy Input, left mouse button
  ```
  `VRPointer.LateUpdate` switches the active controller (left or right) on a
  trigger edge. Both controllers read the same mouse button.
- **Scroll**: `data.scrollDelta = lastSelectedVrController.thumbstick`, which is
  `_vrPlatformHelper.GetThumbstickValue(node)`. `HMUI.ScrollView.CheckScrollInput`
  uses `_platformHelper.GetAnyJoystickMaxAxis()`, but only when
  `_platformHelper.hasInputFocus`. Neither is mouse-aware in mouse mode. Only
  `DevicelessVRHelper` maps these to `Input.GetAxis("Mouse ScrollWheel")`.
  With the PS4 helper, scrolling therefore comes from whatever its thumbstick
  implementation returns [I].
- **Menu / pause button**: `PauseMenuManager`, `InstantMenuButtonTrigger` and
  `MultiplayerLocalActivePlayerInGameMenuViewController` call
  `IVRPlatformHelper.GetMenuButtonDown()`, which is not FPFC-aware.
- `InputActions.Update` (Main): F8 toggles autopilot (`RecPlayBehaviour`) and
  disables FPFC while autopilot plays. F5 is an empty stub. These keys are
  ignored when a UI element is selected or the keyboard is open.

## 5. HMD unmount and input-focus pause [V]

`IVRPlatformHelper` (HMLib) members: `hasInputFocus`, `hasVrFocus`,
`inputFocusWasCapturedEvent`, `inputFocusWasReleasedEvent`,
`vrFocusWasCapturedEvent`, `vrFocusWasReleasedEvent`, `hmdUnmountedEvent`,
`hmdMountedEvent`, `controllersDidChangeReferenceEvent`,
`controllersDidDisconnectEvent`, and the methods `GetNodePose`, `GetTriggerValue`,
`GetThumbstickValue`, `GetAnyJoystickMaxAxis`, `GetMenuButton[Down]`, and so on.

Consumers that pause or disable things:
- `PauseController` (Main): `Start` subscribes `inputFocusWasCapturedEvent` and
  `hmdUnmountedEvent`, each of which calls `Pause()`.
  `OnApplicationPause(true)` also calls `Pause()`. The start-of-level default comes from
  `GetDefaultPausedState()`:
  ```csharp
  if (_vrPlatformHelper.hasInputFocus) return !_vrPlatformHelper.hasVrFocus;
  return true;      // no input focus -> level starts paused
  ```
  It is used in `Start`, `HandleLevelWillStartIntro` and after resume, where it
  re-pauses if the value is true.
- `MultiplayerLocalActivePlayerGameplayManager`, `MultiplayerLocalActivePlayerInGameMenuController`
  (Main): focus, unmount and VR-focus handlers.
- `SongPreviewPlayerPauseOnInputFocusLost`, `AnnotatedBeatmapLevelCollectionsGridView`
  (Main), `DeactivateAnimatorOnInputFocusCapture` and
  `DeactivateVRControllersOnFocusCapture` (HMLib), `HMUI.ScrollView` (scroll
  requires `hasInputFocus`), and `ThrottleWhileOculusRuntimeHMDDown` (HMLib).

**FPFC does not bypass any of this.** None of these classes check FPFC or
`mouseMode`, except `DeactivateVRControllersOnFocusCapture`, which keeps
mouse-mode controllers active. On PC, FPFC "works" without a headset only
because, without an XR device, the bound helper is `DevicelessVRHelper`:
`hasInputFocus = true` and `hasVrFocus = true` by default, and it never raises
events except for debug keys (U = unmount, M = mount, Shift+I/O = input focus
lost/regained, Shift+V/B = VR focus). With a headset attached,
`UnityXRHelper` still raises `inputFocusWasCaptured` and `hmdUnmounted` when
user presence is lost, and that pauses FPFC gameplay.

**For PS4**: the plugin must make the PS4 helper report
`hasInputFocus == true` and `hasVrFocus == true`, and must suppress
`inputFocusWasCapturedEvent`, `hmdUnmountedEvent` and `vrFocusWasCapturedEvent`.
Otherwise the level starts paused or pauses when the HMD is not worn. The
simplest approach is to hook the PS4 helper's getters and event raisers, or to
bind a `DevicelessVRHelper`-like helper [I].

## 6. Platform helper selection and Sony remnants [V]

`MainSystemInit.InstallBindings` (GameInit):
```csharp
if (isRunningFromTests)                         Bind<IVRPlatformHelper>().To<MockVRHelper>()
else if (XRSettings.loadedDeviceName ~ "oculus") Bind(IVRPlatformHelper, OculusVRHelper).FromComponentInNewPrefab(_oculusVRHelperPrefab)
else if (XRSettings.loadedDeviceName ~ "OpenXR") Bind<IVRPlatformHelper>().FromComponentInNewPrefab(_unityXRHelperPrefab)
else                                            Bind<IVRPlatformHelper>().FromComponentInNewPrefab(_devicelessVRHelperPrefab)
```
`MainSystemInit` also has unused serialized fields `_psVRHelperPrefab`
(`PSVRHelper`), `_psVR2HelperPrefab` (`PSVR2Helper`),
`_sonyNetworkPlayerModelPrefab`, `_ps4AchievementIdsModel`,
`_ps5AchievmentIdsModel`, `_ps5ActivityIdsModel` and
`_ps4MaxCachedBeatmapLevels = 4`. It also has
`[Conditional("UNITY_PS4")] InstallPS4Bindings` and
`[Conditional("UNITY_PS5")] InstallPS5Bindings`, whose bodies are empty on PC
(stripped by `#if`). The PS4 build almost certainly binds `PSVRHelper` there [I].

`IVRPlatformHelper` implementations (HMLib): `DevicelessVRHelper`, `MockVRHelper`,
`OculusVRHelper`, `UnityXRHelper`, `PSVRHelper`, `PSVR2Helper`.

`PSVRHelper` on PC is a hollow stub, with the platform code removed by `#if`.
Note that its `_hasInputFocus` field has **no initializer (false)**, while
`_hasVrFocus = true` and `_isMounted = true`. `GetTriggerValue` returns 0,
`GetThumbstickValue` returns zero, and `XRNodeToPSDeviceIndex` maps
RightHand to 0 and LeftHand to 1 (PS Move). The real PS4 implementation should
be checked in the PS4 dump. If it also starts with `hasInputFocus == false` until
a Sony focus callback arrives, `PauseController` starts levels paused (see
section 5).

Other Sony code in the PC build: `PS4AppInit` and `PS5AppInit` (GameInit;
`PS4AppInit` has a `[DllImport("NativePluginPS4Example")] InitializeModules` and
its PC body throws "different platform"), `PS4ActivePublisherSKUSettingsSO`,
`SonyOnGoingToBackgroundSaveHandler`, `SonyBackgroundExecutionHelper`, the
`BGLib.FileStorage.Sony.dll` assembly, the `RuntimePlatformType.PS4/PS5` enum
values, and PS4 auth token platforms in `PlatformUserModel`.

## 7. 1.40.5 vs 1.40.6 (Main.dll) [V]

The decompiled `Main` differs in only three files:
- `PauseController.GetDefaultPausedState`: 1.40.5 returns
  `!_vrPlatformHelper.hasInputFocus`. 1.40.6 also pauses when
  `!hasVrFocus` (code shown in section 5).
- `HealthWarningFlowCoordinator`: 1.40.5 has an extra end-of-life-notice view
  controller in the flow. 1.40.6 removed it.
- `RoomAdjustSettingsViewController`: the inc/dec button interactable bounds are
  swapped (a bug fix).

All FPFC classes (`FirstPersonFlyingController`, `...EnableHandler`, `MouseLook`,
`InputActions`) are identical. GameInit.dll and some other DLLs differ by hash
but were not diffed.

## Open questions for the PS4 dump
- Do `FirstPersonFlyingController`, `FirstPersonFlyingControllerEnableHandler` and
  `MouseLook` exist in PS4 2.04 metadata, and is the handler in the PS4 scenes?
- What does the PS4 `PSVRHelper` do for `hasInputFocus`, `hasVrFocus`,
  `GetTriggerValue` and `GetThumbstickValue`, and when does it raise focus and
  unmount events?
- What does the real `PS4AppInit.TransitionToNextScene` and `InstallPS4Bindings`
  look like?
- Are the legacy `Input` and InputSystem mouse and keyboard backends compiled in
  and fed by a USB mouse on PS4?
