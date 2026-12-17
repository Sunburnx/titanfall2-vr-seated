// A stand-in headset: an OpenXR runtime with a still head and no controllers, so the real game can be tested without
// wearing anything. It saves what the eyes see as pictures. Commands come from a text file, see Commands().
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <share.h>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <deque>
#include <vector>
#include "xr_min.h"

static std::mutex g_mutex;
static std::wstring g_dir;
static std::vector<std::string> g_paths = { "" };
static std::map<XrSpace, int> g_space; static uint64_t g_handle = 100;
static ID3D11Device* g_device; static ID3D11DeviceContext* g_context;
struct Chain { std::vector<ID3D11Texture2D*> images; uint32_t next = 0, last = 0; D3D11_TEXTURE2D_DESC desc; int64_t format; };
static std::map<XrSwapchain, Chain> g_chains;
static std::deque<int> g_states;
static std::string g_dump;
static float g_yaw = 0, g_pitch = 0, g_height = 1.6f, g_x = 0, g_z = 0, g_roll = 0, g_sway = 0, g_eye = 0.032f, g_lens = 1;   // lens 1: wider outside than inside and below than above, like a Quest 3
static const float LOCAL_HEIGHT = 1.6f;
static uint64_t g_frames = 0;

static void Log(const char* f, ...) {
    static std::mutex m; std::lock_guard<std::mutex> l(m);
    static FILE* file = _wfsopen((g_dir + L"\\fake-runtime.log").c_str(), L"w", _SH_DENYWR); if (!file) return;
    va_list a; va_start(a, f); vfprintf(file, f, a); va_end(a); fputc('\n', file); fflush(file);
}
static XrTime Now() {
    LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
    return c.QuadPart / f.QuadPart * 1000000000 + c.QuadPart % f.QuadPart * 1000000000 / f.QuadPart;
}
static Quat mul(Quat a, Quat b) {
    return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static Vec3 rot(Quat q, Vec3 v) { Quat r = mul(mul(q, { v.x, v.y, v.z, 0 }), { -q.x, -q.y, -q.z, q.w }); return { r.x, r.y, r.z }; }
static Pose Compose(Pose a, Pose b) { Vec3 p = rot(a.q, b.p); return { mul(a.q, b.q), { a.p.x + p.x, a.p.y + p.y, a.p.z + p.z } }; }
static Pose Inverse(Pose a) { Quat c = { -a.q.x, -a.q.y, -a.q.z, a.q.w }; Vec3 p = rot(c, a.p); return { c, { -p.x, -p.y, -p.z } }; }
static Pose InStage(int kind, XrTime time = 0) {   // 1 view, 2 local, 3 stage
    if (kind == 2) return { { 0, 0, 0, 1 }, { 0, LOCAL_HEIGHT, 0 } };
    if (kind != 1) return { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    // a real head is never still
    float w = float(double(time % 1000000000000) / 1e9 * 6.2831853 * 0.7), m = g_sway, yaw = g_yaw + m * 0.10f * sinf(w), pitch = g_pitch + m * 0.06f * cosf(w * 1.3f);
    return { mul(mul({ 0, sinf(yaw / 2), 0, cosf(yaw / 2) }, { sinf(pitch / 2), 0, 0, cosf(pitch / 2) }), { 0, 0, sinf(g_roll / 2), cosf(g_roll / 2) }), { g_x + m * 0.04f * cosf(w), g_height + m * 0.015f * sinf(w * 1.7f), g_z + m * 0.04f * sinf(w * 0.8f) } };
}

template <class T> static XrResult List(uint32_t capacity, uint32_t* count, T* out, std::vector<T> values) {
    *count = uint32_t(values.size()); if (!capacity) return 0; if (capacity < values.size()) return -11;
    for (size_t i = 0; i < values.size(); i++) out[i] = values[i];
    return 0;
}
struct ExtensionProperties { XrType type; void* next; char name[128]; uint32_t version; };
static XrResult XRAPI EnumerateExtensions(const char*, uint32_t capacity, uint32_t* count, ExtensionProperties* out) {
    static const char* names[] = { "XR_KHR_D3D11_enable", "XR_KHR_win32_convert_performance_counter_time" };
    *count = 2; if (!capacity) return 0;
    for (int i = 0; i < 2; i++) { strcpy_s(out[i].name, names[i]); out[i].version = 1; }
    return 0;
}
static XrResult XRAPI CreateInstance(const XrInstanceCreateInfo* info, XrInstance* out) {
    for (uint32_t i = 0; i < info->extCount; i++) Log("extension %s", info->exts[i]);
    *out = 1; return 0;
}
struct InstanceProperties { XrType type; void* next; XrVersion version; char name[128]; };
static XrResult XRAPI GetInstanceProperties(XrInstance, InstanceProperties* p) { p->version = 1ull << 48; strcpy_s(p->name, "Stand-in headset"); return 0; }
static XrResult XRAPI GetSystem(XrInstance, const void*, uint64_t* id) { *id = 1; return 0; }
struct SystemProperties { XrType type; void* next; uint64_t id; uint32_t vendor; char name[256]; uint32_t maxHeight, maxWidth, maxLayers; XrBool32 orientation, position; };
static XrResult XRAPI GetSystemProperties(XrInstance, uint64_t, SystemProperties* p) {
    p->id = 1; p->vendor = 0; strcpy_s(p->name, "Stand-in headset"); p->maxHeight = p->maxWidth = 8192; p->maxLayers = 16; p->orientation = p->position = 1; return 0;
}
struct GraphicsRequirements { XrType type; void* next; LUID luid; D3D_FEATURE_LEVEL level; };
static XrResult XRAPI GetGraphicsRequirements(XrInstance, uint64_t, GraphicsRequirements* r) {
    IDXGIFactory1* factory; CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory));
    SIZE_T best = 0; IDXGIAdapter1* a;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d); if (d.DedicatedVideoMemory > best) { best = d.DedicatedVideoMemory; r->luid = d.AdapterLuid; } a->Release();
    }
    factory->Release(); r->level = D3D_FEATURE_LEVEL_11_0; return 0;
}
static XrResult XRAPI EnumerateViewConfigurations(XrInstance, uint64_t, uint32_t c, uint32_t* n, int32_t* out) { return List<int32_t>(c, n, out, { 2 }); }
struct ViewConfigurationProperties { XrType type; void* next; int32_t config; XrBool32 fovMutable; };
static XrResult XRAPI GetViewConfigurationProperties(XrInstance, uint64_t, int32_t c, ViewConfigurationProperties* p) { p->config = c; p->fovMutable = 1; return 0; }
struct ViewConfigurationView { XrType type; void* next; uint32_t width, maxWidth, height, maxHeight, samples, maxSamples; };
static XrResult XRAPI EnumerateViewConfigurationViews(XrInstance, uint64_t, int32_t, uint32_t c, uint32_t* n, ViewConfigurationView* out) {
    *n = 2; if (!c) return 0;
    for (int i = 0; i < 2; i++) { out[i].width = 1200; out[i].height = 1200; out[i].maxWidth = out[i].maxHeight = 8192; out[i].samples = out[i].maxSamples = 1; }
    return 0;
}
static XrResult XRAPI EnumerateBlendModes(XrInstance, uint64_t, int32_t, uint32_t c, uint32_t* n, int32_t* out) { return List<int32_t>(c, n, out, { 1 }); }
struct GraphicsBinding { XrType type; const void* next; ID3D11Device* device; };
struct SessionCreateInfo { XrType type; const void* next; XrFlags64 flags; uint64_t system; };
static XrResult XRAPI CreateSession(XrInstance, const SessionCreateInfo* info, XrSession* out) {
    for (auto* n = static_cast<const XrBase*>(info->next); n; n = static_cast<const XrBase*>(n->next))
        if (n->type == 1000027000) { g_device = reinterpret_cast<const GraphicsBinding*>(n)->device; g_device->GetImmediateContext(&g_context); }
    *out = 7; std::lock_guard<std::mutex> l(g_mutex); g_states = { 1, 2 }; Log("session, device %p", g_device); return g_device ? 0 : -1;
}
static XrResult XRAPI BeginSession(XrSession, const void*) { std::lock_guard<std::mutex> l(g_mutex); g_states.insert(g_states.end(), { 3, 4, 5 }); Log("session begins"); return 0; }
struct SessionStateEvent { XrType type; const void* next; XrSession session; int32_t state; XrTime time; };
static XrResult XRAPI PollEvent(XrInstance, XrEventBuffer* b) {
    std::lock_guard<std::mutex> l(g_mutex); if (g_states.empty()) return XR_EVENT_UNAVAILABLE;
    auto* e = reinterpret_cast<SessionStateEvent*>(b); e->type = 18; e->next = nullptr; e->session = 7; e->state = g_states.front(); e->time = Now(); g_states.pop_front(); return 0;
}
static XrResult XRAPI RequestExit(XrSession) { std::lock_guard<std::mutex> l(g_mutex); g_states.insert(g_states.end(), { 6, 8 }); return 0; }
static XrResult XRAPI EnumerateReferenceSpaces(XrSession, uint32_t c, uint32_t* n, int32_t* out) { return List<int32_t>(c, n, out, { 1, 2, 3 }); }
static XrResult XRAPI CreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo* i, XrSpace* s) { std::lock_guard<std::mutex> l(g_mutex); *s = g_handle++; g_space[*s] = i->refType; return 0; }
static XrResult XRAPI CreateActionSpace(XrSession, const void*, XrSpace* s) { std::lock_guard<std::mutex> l(g_mutex); *s = g_handle++; g_space[*s] = 99; return 0; }
static XrResult XRAPI LocateSpace(XrSpace s, XrSpace b, XrTime time, XrSpaceLocation* out) {
    std::lock_guard<std::mutex> l(g_mutex); int k = g_space[s], kb = g_space[b];
    if (k == 99 || kb == 99) { out->flags = 0; return 0; }
    out->flags = LOC_ALL; out->pose = Compose(Inverse(InStage(kb, time)), InStage(k, time));
    for (auto* n = static_cast<XrBase*>(out->next); n; n = static_cast<XrBase*>(n->next))
        if (n->type == T_SPACE_VELOCITY) { auto* v = reinterpret_cast<XrSpaceVelocity*>(n); v->flags = 3; v->linear = v->angular = { 0, 0, 0 }; }
    return 0;
}
static XrResult XRAPI LocateViews(XrSession, const XrViewLocateInfo* i, XrViewState* st, uint32_t c, uint32_t* n, XrView* v) {
    *n = 2; st->flags = LOC_ALL; if (!c) return 0;
    std::lock_guard<std::mutex> l(g_mutex);
    for (int e = 0; e < 2; e++) {
        v[e].pose = Compose(Compose(Inverse(InStage(g_space[i->space], i->displayTime)), InStage(1, i->displayTime)), { { 0, 0, 0, 1 }, { e ? g_eye : -g_eye, 0, 0 } });
        v[e].fov = { -0.83f, 0.83f, 0.83f, -0.83f };
        if (g_lens) v[e].fov = { e ? -0.70f : -0.94f, e ? 0.94f : 0.70f, 0.77f, -0.94f };
    }
    return 0;
}
static XrResult XRAPI WaitFrame(XrSession, const void*, XrFrameState* f) {
    static XrTime next = 0; XrTime t = Now(); if (next < t - 100000000) next = t;
    if (next > t) Sleep(DWORD((next - t) / 1000000)); next += 13888889;
    f->displayTime = next + 13888889; f->period = 13888889; f->shouldRender = 1; return 0;
}
static DXGI_FORMAT Typeless(int64_t f) {
    switch (f) { case 28: case 29: return DXGI_FORMAT_R8G8B8A8_TYPELESS; case 87: case 91: return DXGI_FORMAT_B8G8R8A8_TYPELESS; case 10: return DXGI_FORMAT_R16G16B16A16_TYPELESS;
    case 24: return DXGI_FORMAT_R10G10B10A2_TYPELESS; case 40: return DXGI_FORMAT_R32_TYPELESS; case 45: return DXGI_FORMAT_R24G8_TYPELESS; default: return DXGI_FORMAT(f); }
}
static XrResult XRAPI EnumerateFormats(XrSession, uint32_t c, uint32_t* n, int64_t* out) { return List<int64_t>(c, n, out, { 29, 91, 28, 87, 10, 24, 40, 45 }); }
struct SwapchainCreateInfo { XrType type; const void* next; XrFlags64 create, usage; int64_t format; uint32_t samples, width, height, faces, arraySize, mips; };
static XrResult XRAPI CreateSwapchain(XrSession, const SwapchainCreateInfo* i, XrSwapchain* out) {
    Chain c; c.format = i->format; D3D11_TEXTURE2D_DESC d = {}; d.Width = i->width; d.Height = i->height; d.MipLevels = i->mips; d.ArraySize = i->arraySize * i->faces; d.Format = Typeless(i->format); d.SampleDesc.Count = i->samples;
    if (i->usage & 1) d.BindFlags |= D3D11_BIND_RENDER_TARGET; if (i->usage & 2) d.BindFlags |= D3D11_BIND_DEPTH_STENCIL; if (i->usage & 4) d.BindFlags |= D3D11_BIND_UNORDERED_ACCESS; if (i->usage & 32) d.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
    for (int k = 0; k < 3; k++) { ID3D11Texture2D* t = nullptr; HRESULT h = g_device->CreateTexture2D(&d, nullptr, &t); if (FAILED(h)) { Log("texture failed %08lx", h); return -2; } c.images.push_back(t); }
    c.desc = d; std::lock_guard<std::mutex> l(g_mutex); *out = g_handle++; g_chains[*out] = c;
    Log("swapchain %llu format %lld %ux%u array %u usage %llx", *out, i->format, i->width, i->height, d.ArraySize, i->usage); return 0;
}
struct SwapchainImage { XrType type; void* next; ID3D11Texture2D* texture; };
static XrResult XRAPI EnumerateImages(XrSwapchain s, uint32_t c, uint32_t* n, SwapchainImage* out) {
    std::lock_guard<std::mutex> l(g_mutex); auto& v = g_chains[s].images; *n = uint32_t(v.size()); if (!c) return 0; for (size_t i = 0; i < v.size(); i++) out[i].texture = v[i]; return 0;
}
static XrResult XRAPI Acquire(XrSwapchain s, const void*, uint32_t* i) { std::lock_guard<std::mutex> l(g_mutex); Chain& c = g_chains[s]; *i = c.next; c.last = c.next; c.next = (c.next + 1) % 3; return 0; }
static XrResult XRAPI DestroySwapchain(XrSwapchain s) { std::lock_guard<std::mutex> l(g_mutex); for (auto* t : g_chains[s].images) t->Release(); g_chains.erase(s); return 0; }

static float Half(uint16_t h) { int e = h >> 10 & 31; float m = float(h & 1023); float v = e ? ldexpf(m + 1024, e - 25) : ldexpf(m, -24); return h >> 15 ? -v : v; }
static void Save(const XrSubImage& image, const std::string& name) {
    auto it = g_chains.find(image.swapchain); if (it == g_chains.end()) return; Chain& c = it->second;
    D3D11_TEXTURE2D_DESC d = c.desc; d.ArraySize = 1; d.MipLevels = 1; d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* t; if (FAILED(g_device->CreateTexture2D(&d, nullptr, &t))) { Log("no staging texture"); return; }
    g_context->CopySubresourceRegion(t, 0, 0, 0, 0, c.images[c.last], D3D11CalcSubresource(0, image.index, c.desc.MipLevels), nullptr);
    D3D11_MAPPED_SUBRESOURCE m; if (FAILED(g_context->Map(t, 0, D3D11_MAP_READ, 0, &m))) { t->Release(); return; }
    int w = image.w, h = image.h; std::vector<uint8_t> px(size_t(w) * h * 4);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t* s = static_cast<uint8_t*>(m.pData) + (y + image.y) * m.RowPitch; uint8_t* o = &px[(size_t(y) * w + x) * 4]; o[3] = 255;
        if (c.format == 10) { auto* p = reinterpret_cast<const uint16_t*>(s) + (x + image.x) * 4; for (int k = 0; k < 3; k++) o[2 - k] = uint8_t(255 * powf((std::min)((std::max)(Half(p[k]), 0.f), 1.f), 1 / 2.2f)); }
        else if (c.format == 24) { uint32_t p = reinterpret_cast<const uint32_t*>(s)[x + image.x]; for (int k = 0; k < 3; k++) o[2 - k] = uint8_t((p >> (10 * k) & 1023) >> 2); }
        else { const uint8_t* p = s + (x + image.x) * 4; bool bgr = c.format == 87 || c.format == 91; for (int k = 0; k < 3; k++) o[k] = p[bgr ? k : 2 - k]; }
    }
    g_context->Unmap(t, 0); t->Release();
    BITMAPFILEHEADER f = { 0x4D42, DWORD(54 + px.size()), 0, 0, 54 }; BITMAPINFOHEADER b = { 40, w, -h, 1, 32, 0, DWORD(px.size()) };
    FILE* file = _wfopen((g_dir + L"\\" + std::wstring(name.begin(), name.end()) + L".bmp").c_str(), L"wb"); if (!file) return;
    fwrite(&f, 1, 14, file); fwrite(&b, 1, 40, file); fwrite(px.data(), 1, px.size(), file); fclose(file);
}
static XrResult XRAPI EndFrame(XrSession, const XrFrameEndInfo* i) {
    std::lock_guard<std::mutex> l(g_mutex); g_frames++;
    if (g_dump.empty() || !i->layerCount) return 0;
    for (uint32_t k = 0; k < i->layerCount; k++) {
        const XrLayerHeader* h = i->layers[k]; Log("%s layer %u type %d space %d", g_dump.c_str(), k, h->type, g_space[h->space]);
        if (h->type == T_LAYER_PROJECTION) {
            auto* p = reinterpret_cast<const XrLayerProjection*>(h);
            for (uint32_t e = 0; e < p->viewCount; e++) {   // is the picture handed back where that eye is?
                Pose now = Compose(Compose(Inverse(InStage(g_space[h->space], i->displayTime)), InStage(1, i->displayTime)), { { 0, 0, 0, 1 }, { e ? 0.032f : -0.032f, 0, 0 } }), off = Compose(Inverse(now), p->views[e].pose);
                Log("%s eye %u off by %.1f %.1f %.1f mm, %.2f deg", g_dump.c_str(), e, off.p.x * 1000, off.p.y * 1000, off.p.z * 1000, 2 * 57.29578f * acosf((std::min)(1.f, fabsf(off.q.w))));
                Save(p->views[e].image, g_dump + (k ? "-layer" + std::to_string(k) : "") + (e ? "-right" : "-left")); }
        } else if (h->type == T_LAYER_QUAD) Save(reinterpret_cast<const XrLayerQuad*>(h)->image, g_dump + "-quad" + std::to_string(k));
    }
    g_dump.clear(); return 0;
}
static XrResult XRAPI StringToPath(XrInstance, const char* s, XrPath* p) {
    std::lock_guard<std::mutex> l(g_mutex); for (size_t i = 1; i < g_paths.size(); i++) if (g_paths[i] == s) { *p = i; return 0; } g_paths.push_back(s); *p = g_paths.size() - 1; return 0;
}
static XrResult XRAPI PathToString(XrInstance, XrPath p, uint32_t n, uint32_t* c, char* s) { std::lock_guard<std::mutex> l(g_mutex); const std::string& t = g_paths[p]; *c = uint32_t(t.size() + 1); if (n) strcpy_s(s, n, t.c_str()); return 0; }
static XrResult XRAPI NewHandle(uint64_t, const void*, uint64_t* out) { std::lock_guard<std::mutex> l(g_mutex); *out = g_handle++; return 0; }
static XrResult XRAPI Profile(XrSession, XrPath, XrProfileState* s) { s->profile = 0; return 0; }
static XrResult XRAPI GetBool(XrSession, const void*, XrStateBool* s) { s->current = s->changed = s->active = 0; s->changeTime = 0; return 0; }
static XrResult XRAPI GetFloat(XrSession, const void*, XrStateFloat* s) { s->current = 0; s->changed = s->active = 0; s->changeTime = 0; return 0; }
static XrResult XRAPI GetVec(XrSession, const void*, XrStateVec2* s) { s->current = { 0, 0 }; s->changed = s->active = 0; s->changeTime = 0; return 0; }
static XrResult XRAPI GetPose(XrSession, const void*, XrStatePose* s) { s->active = 0; return 0; }
static XrResult XRAPI NoBounds(XrSession, int32_t, float* b) { b[0] = b[1] = 0; return 7; }
static XrResult XRAPI CounterToTime(XrInstance, const LARGE_INTEGER* c, XrTime* t) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); *t = c->QuadPart / f.QuadPart * 1000000000 + c->QuadPart % f.QuadPart * 1000000000 / f.QuadPart; return 0; }
static XrResult XRAPI ResultText(XrInstance, int32_t r, char* s) { sprintf_s(s, 64, "XR_RESULT_%d", r); return 0; }
static XrResult XRAPI NoSources(XrSession, const void*, uint32_t, uint32_t* n, XrPath*) { *n = 0; return 0; }
static XrResult XRAPI Ok() { return 0; }

static XrResult XRAPI GetProc(XrInstance, const char* name, PFN_void* out) {
    static const std::map<std::string, void*> table = {
        { "xrGetInstanceProcAddr", GetProc }, { "xrEnumerateInstanceExtensionProperties", EnumerateExtensions }, { "xrCreateInstance", CreateInstance }, { "xrGetInstanceProperties", GetInstanceProperties }, { "xrGetSystem", GetSystem },
        { "xrGetSystemProperties", GetSystemProperties }, { "xrGetD3D11GraphicsRequirementsKHR", GetGraphicsRequirements }, { "xrEnumerateViewConfigurations", EnumerateViewConfigurations }, { "xrGetViewConfigurationProperties", GetViewConfigurationProperties },
        { "xrEnumerateViewConfigurationViews", EnumerateViewConfigurationViews }, { "xrEnumerateEnvironmentBlendModes", EnumerateBlendModes }, { "xrCreateSession", CreateSession }, { "xrBeginSession", BeginSession }, { "xrPollEvent", PollEvent },
        { "xrRequestExitSession", RequestExit }, { "xrEnumerateReferenceSpaces", EnumerateReferenceSpaces }, { "xrCreateReferenceSpace", CreateReferenceSpace }, { "xrCreateActionSpace", CreateActionSpace }, { "xrLocateSpace", LocateSpace },
        { "xrLocateViews", LocateViews }, { "xrWaitFrame", WaitFrame }, { "xrEndFrame", EndFrame }, { "xrEnumerateSwapchainFormats", EnumerateFormats }, { "xrCreateSwapchain", CreateSwapchain }, { "xrEnumerateSwapchainImages", EnumerateImages },
        { "xrAcquireSwapchainImage", Acquire }, { "xrDestroySwapchain", DestroySwapchain }, { "xrStringToPath", StringToPath }, { "xrPathToString", PathToString }, { "xrCreateActionSet", NewHandle }, { "xrCreateAction", NewHandle },
        { "xrGetCurrentInteractionProfile", Profile }, { "xrGetActionStateBoolean", GetBool }, { "xrGetActionStateFloat", GetFloat }, { "xrGetActionStateVector2f", GetVec }, { "xrGetActionStatePose", GetPose }, { "xrGetReferenceSpaceBoundsRect", NoBounds },
        { "xrConvertWin32PerformanceCounterToTimeKHR", CounterToTime }, { "xrResultToString", ResultText }, { "xrStructureTypeToString", ResultText }, { "xrEnumerateBoundSourcesForAction", NoSources },
    };
    auto i = table.find(name); if (i != table.end()) { *out = reinterpret_cast<PFN_void>(i->second); return 0; }
    for (const char* n : { "xrDestroyInstance", "xrDestroySession", "xrEndSession", "xrDestroySpace", "xrBeginFrame", "xrWaitSwapchainImage", "xrReleaseSwapchainImage", "xrDestroyAction", "xrDestroyActionSet", "xrAttachSessionActionSets", "xrSyncActions", "xrSuggestInteractionProfileBindings", "xrApplyHapticFeedback", "xrStopHapticFeedback" })
        if (!strcmp(n, name)) { *out = reinterpret_cast<PFN_void>(Ok); return 0; }
    *out = nullptr; return -7;
}

// one command per line: key <code> <0|1>, mouse <x> <y>, head <yaw> <pitch> <height> [<x> <z> [<roll>]], sway <0|1>, picture <name>
static void Commands() {
    for (;;) {
        Sleep(20); std::wstring path = g_dir + L"\\commands.txt", busy = g_dir + L"\\commands-busy.txt";
        if (!MoveFileExW(path.c_str(), busy.c_str(), MOVEFILE_REPLACE_EXISTING)) continue;
        FILE* f = _wfopen(busy.c_str(), L"r"); if (!f) continue; char line[256];
        auto layer = reinterpret_cast<void (*)(int, int, int)>(GetProcAddress(GetModuleHandleW(L"kbm-vr-layer.dll"), "KbmTest"));
        while (fgets(line, 256, f)) {
            std::istringstream s(line); std::string what; s >> what; float a = 0, b = 0, c = 0;
            if (what == "picture") { std::string n; s >> n; std::lock_guard<std::mutex> l(g_mutex); g_dump = n; }
            else if (what == "wait") { s >> a; Sleep(DWORD(a)); }
            else { s >> a >> b >> c; if (what == "key" && layer) layer(1, int(a), int(b)); if (what == "mouse" && layer) layer(2, int(a), int(b));
                   if (what == "eye") { std::lock_guard<std::mutex> l(g_mutex); g_eye = a; }
                   if (what == "lens") { std::lock_guard<std::mutex> l(g_mutex); g_lens = a; }
                   if (what == "sway") { std::lock_guard<std::mutex> l(g_mutex); g_sway = a; }
                   if (what == "head") { std::lock_guard<std::mutex> l(g_mutex); g_yaw = a / 57.29578f; g_pitch = b / 57.29578f; if (c) g_height = c; float x, z; if (s >> x >> z) { g_x = x; g_z = z; } if (s >> x) g_roll = x / 57.29578f; } }
            Log("frame %llu: %s", g_frames, line);
        }
        fclose(f); DeleteFileW(busy.c_str());
    }
}
struct RuntimeRequest { int32_t type; uint32_t version; size_t size; uint32_t interfaceVersion; XrVersion api; PFN_GetProc getProc; };
extern "C" __declspec(dllexport) XrResult XRAPI xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo* l, RuntimeRequest* r) {
    r->interfaceVersion = 1; r->api = (1ull << 48) | (1ull << 32); if (r->api > l->maxApi) r->api = l->maxApi; r->getProc = GetProc;
    static bool started = false; if (!started) { started = true; std::thread(Commands).detach(); }
    Log("runtime loaded"); return 0;
}
BOOL APIENTRY DllMain(HMODULE m, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { wchar_t p[MAX_PATH]; GetModuleFileNameW(m, p, MAX_PATH); g_dir = p; g_dir.resize(g_dir.find_last_of(L'\\')); HMODULE pin; GetModuleHandleExW(1 | 4, reinterpret_cast<LPCWSTR>(&g_dir), &pin); }
    return TRUE;
}
