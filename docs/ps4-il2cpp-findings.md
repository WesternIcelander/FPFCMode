# PS4 IL2CPP findings (CUSA12878, patch 2.04, Unity 2022.3.33f1)

Source: Il2CppInspectorRedux 2026.2 dump of the patch0 `Il2cppUserAssemblies.prx` + `global-metadata.dat` (v31).
Raw dump and regeneration steps: `PS4/Analysis/CUSA12878-2.04/il2cpp/` (README.md there).

All addresses below are **VAs in the PRX = offsets from the module's load base** (first PT_LOAD has vaddr 0).
Runtime address = `Il2cppUserAssemblies.prx` text base + VA. File offset of a text VA = VA + 0x4000.
Range notation is `start-end`. Every IL2CPP method takes a trailing hidden `const MethodInfo*` argument
(instance methods: `this` first). Calling convention: SysV x86-64.

## 1. FPFC classes: bodies are present

`FirstPersonFlyingController : MonoBehaviour` (global namespace, TypeDefIndex 5033)
- Fields: `float _moveSensitivity` 0x20, `Transform _transform` 0x28, `Camera _camera` 0x30, `float _cameraFov` 0x38,
  `VRCenterAdjust _centerAdjust` 0x40, `VRController _controller0` 0x48, `VRController _controller1` 0x50,
  `GameObject[] _controllerModels` 0x58, `MouseLook _mouseLook` 0x60,
  `UnityEngine.SpatialTracking.TrackedPoseDriver _trackedPoseDriver` 0x68, `Transform _cameraTransform` 0x70,
  `StereoTargetEyeMask _originalStereoTargetEyeMask` 0x78, `float _originalCameraFov` 0x7C, `bool _overrideDisableMovement` 0x80
- `.ctor()` 0x01BA5AA0-0x01BA5B60
- `void OnEnable()` 0x01BA3E50-0x01BA4400
- `void OnDisable()` 0x01BA4560-0x01BA4A80
- `void Update()` 0x01BA4A80-0x01BA5220
- `void Inject(Camera, VRCenterAdjust, VRController controller0, VRController controller1, TrackedPoseDriver, bool overrideDisableMovement)` 0x01BA5950-0x01BA5AA0

`FirstPersonFlyingControllerEnableHandler : MonoBehaviour` (global, 5034)
- `const KeyCode kKeyToToggleFPFC = F11`; `FirstPersonFlyingController _flyingController` 0x20; `CommandLineParserResult _commandLineParserResult` 0x28
- `bool flyingControllerEnabled` get 0x01BA5B90-0x01BA5BF0, set 0x01BA5BF0-0x01BA5C50 (private)
- `.ctor()` 0x01BA5DE0-0x01BA5E20
- `[Inject] void InstallDependencies(CommandLineParserResult)` 0x01BA5C50-0x01BA5DE0
- **No `Start`/`Update` method exists** (none in metadata, so not a stripped body). F11-polling code is not in the PS4 build
  (inference: compiled out for console). Compare with the PC version.

`MouseLook` (global, 5035; plain class used by FirstPersonFlyingController): `Init(Transform)` 0x01BA4400,
`LookRotation(Transform character, Transform camera)` 0x01BA5220-0x01BA5950, `SetCursorLock(bool)` 0x01BA44D0,
`UpdateCursorLock()` 0x01BA5EC0, `InternalLockUpdate()` 0x01BA5ED0, `SetRotations(Quaternion,Quaternion)` 0x01BA5E20,
`ClampRotationAroundXAxis` 0x01BA5E40, `.ctor` 0x01BA5B60. Fields: `_xSensitivity` 0x10, `_ySensitivity` 0x14, `_lockCursor` 0x2C, `_cursorIsLocked` 0x50.

`BeatmapEditorStartTestLevelData.FpfcData` (struct, global, nested; 5249): `bool enabled` 0x00. Used as field `fpfc` @0x00 of `BeatmapEditorStartTestLevelData`. No methods.

`BeatSaber.Init.BSAppInit : AppInit` (abstract, 17673): `static readonly ArgumentOption kFPFCOption` (static off 0x00), plus kEditorModeOption 0x20, kAutoPlayOption 0x40, ...
- `.cctor` 0x0039A610-0x0039ABA0 (initialises kFPFCOption), `.ctor` 0x0039A580, `PreloadAsync()` 0x00399D00, `InstallBindings()` 0x00399E70-0x0039A1B0,
  `commandLineArguments` get 0x00399CC0 / set 0x00399CE0 (backing field 0x50).

`PS5AppInit : BSAppInit` (global, 17009): `bool _launchingWithFPFCEnabled` 0xB0. Methods: `PreloadAsync` 0x009FB180, `AppStartAndMultiSceneEditorSetup` 0x009FB2B0,
`RepeatableSetupAsync` 0x009FB330, `TransitionToNextScene` 0x009FB440, `TransitionToNextSceneInternal` 0x009FB600, `InstallBindings` 0x009FB650-0x009FB990, `.ctor` 0x009FB990.
`PS4AppInit` (17007) has **no** FPFC field: `InstallBindings` 0x009FA250-0x009FA9F0, `AppStartAndMultiSceneEditorSetup` 0x009F9A10, `TransitionToNextScene` 0x009F9E90,
static `PS4PlatformManager _ps4PlatformManager`, static `PSVRDeviceManager _psvrDeviceManager`.

## 2. Other Fpfc/FPFC/FirstPerson names
Only: `CameraView.FirstPerson = 0` (enum, 5085) and `ObjectsMovementRecorderSerializedMethods.kFirstPersonCameraView = "FirstPerson"` (const). Nothing else.

## 3. VR platform helpers
`IVRPlatformHelper` (15390) implementers: `PSVRHelper` (PS4), `PSVR2Helper` (PS5), `DevicelessVRHelper`, `MockVRHelper`, `OculusVRHelper`, `UnityXRHelper`.

`PSVRHelper : MonoBehaviour, IVRPlatformHelper` (global, 15419). Fields: events 0x20-0x58 (inputFocusWasCaptured 0x20, inputFocusWasReleased 0x28, vrFocusWasCaptured 0x30, vrFocusWasReleased 0x38,
hmdUnmounted 0x40, hmdMounted 0x48, controllersDidChangeReference 0x50, controllersDidDisconnect 0x58), `_didGetNodeStatesThisFrame` 0x60, `List<XRNodeState> _nodeStates` 0x68,
`bool _hasInputFocus` 0x70, `bool _hasVrFocus` 0x71, `bool _isMounted` 0x72, `[Inject] PSVRDeviceManager _psvrDeviceManager` 0x78.
- `get_hasInputFocus` 0x019814A0 (verified: `movzx eax, byte [rdi+0x70]; ret`), `get_hasVrFocus` 0x019814B0, `get_isAlwaysWireless` 0x019814C0, `get_vrPlatformSDK` 0x019814D0
- event add/remove 0x01980BA0-0x019814A0 (hmdUnmounted add 0x01981020, hmdMounted add 0x01981140)
- `Start()` 0x019814E0, `OnDestroy()` 0x01981620, `Update()` 0x01981780-0x019818F0 (likely updates focus/mount state), `LateUpdate()` 0x019818F0
- `bool GetNodePose(XRNode, int idx, out Vector3, out Quaternion)` 0x01981CA0-0x01982200
- `float GetTriggerValue(XRNode)` 0x019823A0-0x01982420; `Vector2 GetThumbstickValue(XRNode)` 0x01982420
- `TryGetPoseOffsetForNode` 0x019819F0, `XRNodeToPSDeviceIndex` (static) 0x01981AD0, `GetMenuButton` 0x01982470, `GetMenuButtonDown` 0x01982550,
  `TriggerHapticPulse` 0x01981900, `StopHaptics` 0x019819E0, `HandleMoveDeviceDidDisconnectEvent` 0x01981760, `.ctor` 0x01982650

`PSVRDeviceManager : ITickable` (15418): `Tick()` 0x0197B940, `UpdateMoveTransforms()` 0x0197BC80, `GetMovePosition(int)` 0x0197DD80, `GetMoveRotation(int)` 0x0197DDF0,
`GetPSMoveButtonDown(int, PSMoveButton)` 0x0197DE60, `GetPSMoveAnalog(int)` 0x0197DEC0 (trigger), `Recenter()` 0x0197DF20, `OnDeviceEvent(PlayStationVR.deviceEventType,int)` 0x0197D0A0,
`StartVRInit()` 0x0197B870, `VRShutdown()` 0x0197C210, `SetupHmdDevice()` 0x0197C600, `vrState` get 0x0197B400. Fields: `PSMoveDevice[] _psMoveDevices` 0x18, `_vrState` 0x30, `_debugSkipHmdRequirement` 0x4A.

`UnityEngine.PS4.VR.PlayStationVR` (17722): `hmdMount` get 0x02F14720 (`VRDeviceMorpheus::GetHmdMountStatus` icall), `GetCurrentDeviceStatus()` 0x02F146D0, `SetOutputModeHMD` 0x02F149F0, `onDeviceEvent` add 0x02F14880.

`VRController : MonoBehaviour` (15427): `triggerValue` get 0x01986CF0, `position` get 0x01986AF0, `rotation` get 0x01986BC0, `mouseMode` get 0x019870D0 / set 0x019870E0 (field `_mouseMode` 0x69),
`Update()` 0x01987770-0x01987B30, `UpdateAnchorOffsetPose()` 0x01987220, `Init(IVRPlatformHelper)` 0x019874C0 (field `_vrPlatformHelper` 0x38), `OnEnable` 0x01987740.

## 4. Engine / UI APIs (all have bodies; Unity engine methods are icall thunks into eboot.bin)
- `UnityEngine.XR.XRDevice.DisableAutoXRCameraTracking(Camera, bool)` 0x031EC660-0x031EC6C0
- `UnityEngine.SpatialTracking.TrackedPoseDriver` (18338): `OnEnable` 0x02F17430, `OnDisable` 0x02F17560, `Update` 0x02F176C0, `OnBeforeRender` 0x02F176E0, `PerformUpdate` 0x02F17B00, `SetLocalTransform` 0x02F17700 (also an InputSystem.XR TrackedPoseDriver exists, 7410)
- `UnityEngine.Input`: `GetKey(KeyCode)` 0x02EC91C0 (same body as `GetKeyInt`), `GetKeyDown` 0x02EC9260, `GetAxis(string)` 0x02EC9080, `GetAxisRaw` 0x02EC90D0,
  `GetMouseButton(int)` 0x02EC92B0, `GetMouseButtonDown` 0x02EC9300, `mousePosition` get 0x02EC9680 (`get_mousePosition_Injected` 0x02EC9710), `mousePresent` get 0x02EC9AC0, `mouseScrollDelta` 0x02EC9760
- `UnityEngine.Cursor.lockState` get 0x02E4A8F0, **set 0x02E4A940**; `visible` set 0x02E4A8A0 (no getter in build)
- `VRUIControls.VRInputModule` (17615): `Process()` 0x031F5A40, `GetMousePointerEventData(int)` 0x031F2DA0, `ProcessMousePress` 0x031F5D40, `useMouseForPressInput` get/set 0x01026120/0x01026130
- `VRUIControls.VRPointer` (17617): `LateUpdate()` 0x031F9BA0, `Process(PointerEventData)` 0x031F6D10, `OnApplicationFocus(bool)` 0x031FAC80, `IsLeftControllerDown` 0x031FA060, `IsRightControllerDown` 0x031FA0B0
- `VRController`: see section 3.

## 5. RVA / hooking notes
- PRX e_type is 0xFE18 (ET_SCE_DYNAMIC). Text PT_LOAD vaddr 0 (file 0x4000), RELRO at VA 0x4000000, data at VA 0x4400000. Runtime addr = module base + VA, where module base is the
  start of the first (text) segment as reported by `sceKernelGetModuleInfo`/GoldHEN for `Il2cppUserAssemblies.prx`.
- No interface/abstract method has an address (expected). Identical-code-folding is present: several methods share one address
  (e.g. `Input.GetKey`/`GetKeyInt`, `BSRuntimePlatform.IsSteam`/`GetPlatformType`, `PS4AppInit.__n__0`/`PS5AppInit.__n__0`); hooking a folded body affects all of them.
- Trampolines must handle position-dependent prologues: many functions load `[rip+X]` (MethodInfo/class pointers) in the first instructions.
