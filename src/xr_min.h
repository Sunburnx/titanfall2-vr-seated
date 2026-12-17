// The small part of the OpenXR ABI this layer needs, checked against the Khronos headers (1.1.65).
#pragma once
#include <cstddef>
#include <cstdint>

#define XRAPI __stdcall
typedef int32_t XrResult;
typedef int32_t XrType;
typedef uint32_t XrBool32;
typedef uint64_t XrFlags64, XrPath, XrVersion, XrInstance, XrSession, XrSpace, XrAction, XrActionSet, XrSwapchain, XrHandTracker;
typedef int64_t XrTime;

enum { XR_SUCCESS = 0, XR_EVENT_UNAVAILABLE = 4, XR_ERROR_INITIALIZATION_FAILED = -6 };
enum {
    T_VIEW_LOCATE_INFO = 6, T_VIEW = 7, T_VIEW_STATE = 11, T_ACTION_STATE_GET_INFO = 58,
    T_LAYER_PROJECTION = 35, T_LAYER_QUAD = 36, T_REFERENCE_SPACE_CREATE_INFO = 37,
    T_SPACE_LOCATION = 42, T_SPACE_VELOCITY = 43, T_EVENT_PROFILE_CHANGED = 52, T_LAYER_CYLINDER = 1000017000,
};
enum { REF_VIEW = 1, REF_LOCAL = 2, REF_STAGE = 3 };
enum { LOC_ORIENTATION_VALID = 1, LOC_POSITION_VALID = 2, LOC_ORIENTATION_TRACKED = 4, LOC_POSITION_TRACKED = 8, LOC_ALL = 15 };

struct Quat { float x, y, z, w; };
struct Vec3 { float x, y, z; };
struct Vec2 { float x, y; };
struct Pose { Quat q; Vec3 p; };

struct XrBase { XrType type; void* next; };
struct XrApplicationInfo { char app[128]; uint32_t appVersion; char engine[128]; uint32_t engineVersion; XrVersion api; };
struct XrInstanceCreateInfo { XrType type; const void* next; XrFlags64 flags; XrApplicationInfo app; uint32_t layerCount; const char* const* layers; uint32_t extCount; const char* const* exts; };
struct XrReferenceSpaceCreateInfo { XrType type; const void* next; int32_t refType; Pose pose; };
struct XrActionSpaceCreateInfo { XrType type; const void* next; XrAction action; XrPath sub; Pose pose; };
struct XrSpaceLocation { XrType type; void* next; XrFlags64 flags; Pose pose; };
struct XrSpaceVelocity { XrType type; void* next; XrFlags64 flags; Vec3 linear, angular; };
struct XrFrameState { XrType type; void* next; XrTime displayTime; int64_t period; XrBool32 shouldRender; };
struct XrLayerHeader { XrType type; const void* next; XrFlags64 flags; XrSpace space; };
struct XrFrameEndInfo { XrType type; const void* next; XrTime displayTime; int32_t blend; uint32_t layerCount; const XrLayerHeader* const* layers; };
struct XrViewState { XrType type; void* next; XrFlags64 flags; };
struct XrViewLocateInfo { XrType type; const void* next; int32_t config; XrTime displayTime; XrSpace space; };
struct XrFov { float l, r, u, d; };
struct XrView { XrType type; void* next; Pose pose; XrFov fov; };
struct XrActionCreateInfo { XrType type; const void* next; char name[64]; int32_t actionType; uint32_t subCount; const XrPath* subs; char localized[128]; };
struct XrActionSuggestedBinding { XrAction action; XrPath binding; };
struct XrSuggestedBindings { XrType type; const void* next; XrPath profile; uint32_t count; const XrActionSuggestedBinding* bindings; };
struct XrProfileState { XrType type; void* next; XrPath profile; };
struct XrActionStateGetInfo { XrType type; const void* next; XrAction action; XrPath sub; };
struct XrStateBool { XrType type; void* next; XrBool32 current, changed; XrTime changeTime; XrBool32 active; };
struct XrStateFloat { XrType type; void* next; float current; XrBool32 changed; XrTime changeTime; XrBool32 active; };
struct XrStateVec2 { XrType type; void* next; Vec2 current; XrBool32 changed; XrTime changeTime; XrBool32 active; };
struct XrStatePose { XrType type; void* next; XrBool32 active; };
struct XrSubImage { XrSwapchain swapchain; int32_t x, y, w, h; uint32_t index; };
struct XrProjectionView { XrType type; const void* next; Pose pose; XrFov fov; XrSubImage image; };
struct XrLayerProjection { XrType type; const void* next; XrFlags64 flags; XrSpace space; uint32_t viewCount; const XrProjectionView* views; };
// quad and cylinder layers share everything up to the pose
struct XrLayerQuad { XrType type; const void* next; XrFlags64 flags; XrSpace space; int32_t eye; XrSubImage image; Pose pose; float w, h; };
struct XrLayerCylinder { XrType type; const void* next; XrFlags64 flags; XrSpace space; int32_t eye; XrSubImage image; Pose pose; float radius, angle, aspect; };
struct XrHandJointLocations { XrType type; void* next; XrBool32 active; uint32_t count; void* joints; };
struct XrEventBuffer { XrType type; const void* next; uint8_t data[4000]; };
struct XrEventProfileChanged { XrType type; const void* next; XrSession session; };

typedef void (XRAPI* PFN_void)(void);
typedef XrResult (XRAPI* PFN_GetProc)(XrInstance, const char*, PFN_void*);
struct XrApiLayerCreateInfo;
typedef XrResult (XRAPI* PFN_CreateLayerInstance)(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo*, XrInstance*);
struct XrApiLayerNextInfo { int32_t type; uint32_t version; size_t size; char name[256]; PFN_GetProc nextGetProc; PFN_CreateLayerInstance nextCreate; XrApiLayerNextInfo* next; };
struct XrApiLayerCreateInfo { int32_t type; uint32_t version; size_t size; void* loader; char settings[512]; XrApiLayerNextInfo* nextInfo; };
struct XrNegotiateLoaderInfo { int32_t type; uint32_t version; size_t size; uint32_t minInterface, maxInterface; XrVersion minApi, maxApi; };
struct XrNegotiateApiLayerRequest { int32_t type; uint32_t version; size_t size; uint32_t interfaceVersion; XrVersion api; PFN_GetProc getProc; PFN_CreateLayerInstance create; };
