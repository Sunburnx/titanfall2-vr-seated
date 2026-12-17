// Runs the layer against a fake headset runtime and checks what the game would see.
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "xr_min.h"

static int g_failed = 0;
#define CHECK(c, ...) do { bool ok = (c); printf("%s  ", ok ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok) g_failed++; } while (0)

// ---------- fake runtime: the head sits 1.5 m up and 0.2 m right of the origin, yawed by g_headYaw ----------
static float g_headYaw = 0;
static std::vector<std::string> g_paths = { "" };
static std::map<XrSpace, int> g_kind; static XrSpace g_nextSpace = 100; static XrTime g_time = 1000000000;
static Pose g_submitted; static XrSpace g_submittedSpace;
static Quat yaw(float r) { return { 0, sinf(r / 2), 0, cosf(r / 2) }; }
static float g_lean = 0;
static Pose Head() { return { yaw(g_headYaw), { 0.2f + g_lean, 1.5f, 0 } }; }
static Quat mul(Quat a, Quat b) {
    return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static Vec3 rot(Quat q, Vec3 v) { Quat r = mul(mul(q, { v.x, v.y, v.z, 0 }), { -q.x, -q.y, -q.z, q.w }); return { r.x, r.y, r.z }; }
static Vec3 fwd(Pose p) { return rot(p.q, { 0, 0, -1 }); }
static float yawDeg(Pose p) { Vec3 f = fwd(p); return atan2f(-f.x, -f.z) * 57.29578f; }
static float pitchDeg(Pose p) { return asinf(fwd(p).y) * 57.29578f; }
static float wrapDeg(float a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }
static float dist(Vec3 a, Vec3 b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }

static XrResult XRAPI StringToPath(XrInstance, const char* s, XrPath* p) {
    for (size_t i = 1; i < g_paths.size(); i++) if (g_paths[i] == s) { *p = i; return 0; }
    g_paths.push_back(s); *p = g_paths.size() - 1; return 0;
}
static XrResult XRAPI PathToString(XrInstance, XrPath p, uint32_t n, uint32_t* out, char* s) { strcpy_s(s, n, g_paths[p].c_str()); *out = uint32_t(g_paths[p].size() + 1); return 0; }
static XrResult XRAPI CreateSession(XrInstance, const void*, XrSession* s) { *s = 7; return 0; }
static XrResult XRAPI CreateRef(XrSession, const XrReferenceSpaceCreateInfo* i, XrSpace* s) { *s = g_nextSpace++; g_kind[*s] = i->refType; return 0; }
static XrResult XRAPI CreateActionSpace(XrSession, const XrActionSpaceCreateInfo*, XrSpace* s) { *s = g_nextSpace++; g_kind[*s] = 99; return 0; }
static XrResult XRAPI LocateSpace(XrSpace s, XrSpace b, XrTime, XrSpaceLocation* l) {
    int k = g_kind[s], kb = g_kind[b];
    if (k == 99 || kb == 99) { l->flags = 0; return 0; }        // no controllers awake
    l->flags = LOC_ALL; l->pose = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
    if (k == REF_VIEW && kb != REF_VIEW) l->pose = Head();
    return 0;
}
static XrResult XRAPI LocateViews(XrSession, const XrViewLocateInfo*, XrViewState* s, uint32_t, uint32_t* n, XrView* v) { s->flags = LOC_ALL; *n = 2; v[0].pose = v[1].pose = Head(); return 0; }
static XrResult XRAPI WaitFrame(XrSession, const void*, XrFrameState* f) { Sleep(11); g_time += 11000000; f->displayTime = g_time; return 0; }
static XrResult XRAPI EndFrame(XrSession, const XrFrameEndInfo* i) { auto* p = reinterpret_cast<const XrLayerProjection*>(i->layers[0]); g_submitted = p->views[0].pose; g_submittedSpace = p->space; return 0; }
static XrResult XRAPI Profile(XrSession, XrPath, XrProfileState* s) { s->profile = 0; return 0; }
static XrResult XRAPI Poll(XrInstance, XrEventBuffer*) { return XR_EVENT_UNAVAILABLE; }
static XrResult XRAPI GetBool(XrSession, const XrActionStateGetInfo*, XrStateBool* s) { s->current = s->active = 0; return 0; }
static XrResult XRAPI GetFloat(XrSession, const XrActionStateGetInfo*, XrStateFloat* s) { s->current = 0; s->active = 0; return 0; }
static XrResult XRAPI GetVec(XrSession, const XrActionStateGetInfo*, XrStateVec2* s) { s->current = { 0, 0 }; s->active = 0; return 0; }
static XrResult XRAPI GetPose(XrSession, const XrActionStateGetInfo*, XrStatePose* s) { s->active = 0; return 0; }
static XrResult XRAPI Ok() { return 0; }
static XrResult XRAPI RuntimeProc(XrInstance, const char* n, PFN_void* f) {
    static const std::map<std::string, void*> table = {
        { "xrStringToPath", StringToPath }, { "xrPathToString", PathToString }, { "xrCreateSession", CreateSession }, { "xrCreateReferenceSpace", CreateRef }, { "xrCreateActionSpace", CreateActionSpace },
        { "xrLocateSpace", LocateSpace }, { "xrLocateViews", LocateViews }, { "xrWaitFrame", WaitFrame }, { "xrEndFrame", EndFrame }, { "xrGetCurrentInteractionProfile", Profile }, { "xrPollEvent", Poll },
        { "xrGetActionStateBoolean", GetBool }, { "xrGetActionStateFloat", GetFloat }, { "xrGetActionStateVector2f", GetVec }, { "xrGetActionStatePose", GetPose } };
    auto i = table.find(n); *f = reinterpret_cast<PFN_void>(i == table.end() ? (void*)Ok : i->second); return 0;
}
static XrResult XRAPI RuntimeCreate(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo*, XrInstance* i) { *i = 1; return 0; }

// ---------- the game's side ----------
static PFN_GetProc g_proc;
template <class F> static F Fn(const char* name) { PFN_void f = nullptr; g_proc(1, name, &f); return reinterpret_cast<F>(f); }
static void (*KbmTest)(int, int, int);
static XrSpace g_stage, g_viewSpace, g_grip[2], g_aim[2];
static XrPath P(const char* s) { XrPath p; StringToPath(1, s, &p); return p; }
static auto Frame() {
    XrFrameState f = {}; Fn<XrResult(XRAPI*)(XrSession, const void*, XrFrameState*)>("xrWaitFrame")(7, nullptr, &f);
    Fn<XrResult(XRAPI*)(XrSession, const void*)>("xrSyncActions")(7, nullptr); return f.displayTime;
}
static Pose Where(XrSpace s, XrSpace base, Vec3* velocity = nullptr, XrFlags64* flags = nullptr) {
    XrSpaceVelocity v = { T_SPACE_VELOCITY }; XrSpaceLocation l = { T_SPACE_LOCATION, &v };
    Fn<decltype(&LocateSpace)>("xrLocateSpace")(s, base, g_time, &l);
    if (velocity) *velocity = v.linear; if (flags) *flags = l.flags; return l.pose;
}
static Pose View() { XrViewLocateInfo i = { T_VIEW_LOCATE_INFO, nullptr, 2, g_time, g_stage }; XrViewState s = { T_VIEW_STATE }; XrView v[2] = {}; uint32_t n; Fn<decltype(&LocateViews)>("xrLocateViews")(7, &i, &s, 2, &n, v); return v[0].pose; }
static XrStateFloat Float(XrAction a, XrPath sub) { XrActionStateGetInfo i = { T_ACTION_STATE_GET_INFO, nullptr, a, sub }; XrStateFloat s = {}; Fn<decltype(&GetFloat)>("xrGetActionStateFloat")(7, &i, &s); return s; }
static bool Bool(XrAction a, XrPath sub) { XrActionStateGetInfo i = { T_ACTION_STATE_GET_INFO, nullptr, a, sub }; XrStateBool s = {}; Fn<decltype(&GetBool)>("xrGetActionStateBoolean")(7, &i, &s); return s.current; }
static Vec2 Stick(XrAction a, XrPath sub) { XrActionStateGetInfo i = { T_ACTION_STATE_GET_INFO, nullptr, a, sub }; XrStateVec2 s = {}; Fn<decltype(&GetVec)>("xrGetActionStateVector2f")(7, &i, &s); return s.current; }
static void Run(int n) { while (n--) Frame(); }
static void Mouse(int x, int y) { KbmTest(2, x, y); Frame(); }
static void Press(int vk, bool down) { KbmTest(1, vk, down); }

int main() {
    HMODULE dll = LoadLibraryW(L"kbm-vr-layer.dll");
    if (!dll) { printf("cannot load the layer: %lu\n", GetLastError()); return 1; }
    KbmTest = reinterpret_cast<decltype(KbmTest)>(GetProcAddress(dll, "KbmTest"));
    auto negotiate = reinterpret_cast<XrResult(XRAPI*)(const XrNegotiateLoaderInfo*, const char*, XrNegotiateApiLayerRequest*)>(GetProcAddress(dll, "xrNegotiateLoaderApiLayerInterface"));
    KbmTest(0, 1, 1); KbmTest(5, 0, 0);   // toggle grip, gun in hand, the controller exactly where the gun goes
    XrNegotiateLoaderInfo loader = { 1, 1, sizeof(loader), 1, 1, 1, 0x1000100000000ull }; XrNegotiateApiLayerRequest request = { 2, 1, sizeof(request) };
    CHECK(negotiate(&loader, "x", &request) == 0, "loader accepts the layer");
    XrApiLayerNextInfo next = { 5, 1, sizeof(next), "x", RuntimeProc, RuntimeCreate, nullptr }; XrApiLayerCreateInfo create = { 4, 1, sizeof(create), nullptr, "", &next };
    XrInstanceCreateInfo info = {}; strcpy_s(info.app.app, "test"); XrInstance instance = 0;
    CHECK(request.create(&info, &create, &instance) == 0 && instance == 1, "instance created");
    g_proc = request.getProc;

    XrPath left = P("/user/hand/left"), right = P("/user/hand/right");
    enum : XrAction { GRIP = 11, AIM, TRIG, SQZ, STK, STKCLICK, PRIM, SEC };
    std::vector<XrActionSuggestedBinding> b;
    for (int h = 0; h < 2; h++) {
        std::string base = h ? "/user/hand/right/input/" : "/user/hand/left/input/";
        std::pair<XrAction, const char*> list[] = { { GRIP, "grip/pose" }, { AIM, "aim/pose" }, { TRIG, "trigger/value" }, { SQZ, "squeeze/value" }, { STK, "thumbstick" }, { STKCLICK, "thumbstick/click" }, { PRIM, h ? "a/click" : "x/click" }, { SEC, h ? "b/click" : "y/click" } };
        for (auto& i : list) b.push_back({ i.first, P((base + i.second).c_str()) });
    }
    XrSuggestedBindings s = { 51, nullptr, P("/interaction_profiles/oculus/touch_controller"), uint32_t(b.size()), b.data() };
    Fn<XrResult(XRAPI*)(XrInstance, const XrSuggestedBindings*)>("xrSuggestInteractionProfileBindings")(1, &s);
    XrSession session; Fn<decltype(&CreateSession)>("xrCreateSession")(1, nullptr, &session);
    XrReferenceSpaceCreateInfo ref = { T_REFERENCE_SPACE_CREATE_INFO, nullptr, REF_STAGE, { { 0, 0, 0, 1 } } };
    Fn<decltype(&CreateRef)>("xrCreateReferenceSpace")(7, &ref, &g_stage); ref.refType = REF_VIEW; Fn<decltype(&CreateRef)>("xrCreateReferenceSpace")(7, &ref, &g_viewSpace);
    for (int h = 0; h < 2; h++) {
        XrActionSpaceCreateInfo a = { 38, nullptr, GRIP, h ? right : left, { { 0, 0, 0, 1 } } };
        Fn<decltype(&CreateActionSpace)>("xrCreateActionSpace")(7, &a, &g_grip[h]); a.action = AIM; Fn<decltype(&CreateActionSpace)>("xrCreateActionSpace")(7, &a, &g_aim[h]);
    }
    Run(3);
    XrEventBuffer event = {}; auto poll = Fn<decltype(&Poll)>("xrPollEvent");
    CHECK(poll(1, &event) == 0 && event.type == T_EVENT_PROFILE_CHANGED && poll(1, &event) == XR_EVENT_UNAVAILABLE, "controllers announced once");
    XrProfileState profile = {}; Fn<decltype(&Profile)>("xrGetCurrentInteractionProfile")(7, right, &profile);
    CHECK(profile.profile == s.profile, "reports Touch controllers");
    XrFlags64 flags; Pose aim = Where(g_aim[1], g_stage, nullptr, &flags);
    CHECK(flags == LOC_ALL && fabsf(yawDeg(aim)) < 0.1f && fabsf(pitchDeg(aim)) < 0.1f, "gun points straight ahead (yaw %.2f pitch %.2f)", yawDeg(aim), pitchDeg(aim));
    CHECK(fabsf(pitchDeg(Where(g_grip[1], g_stage)) - 60) < 0.2f, "grip tilted 60 degrees up from the pointing direction");

    Mouse(1800, 0);   // 0.05 degrees a count: 90 to the right
    Pose view = View(), head = Where(g_viewSpace, g_stage); aim = Where(g_aim[1], g_stage);
    CHECK(fabsf(yawDeg(view) + 90) < 0.1f && fabsf(yawDeg(aim) + 90) < 0.1f, "mouse right turns view and gun right (view %.1f gun %.1f)", yawDeg(view), yawDeg(aim));
    CHECK(dist(view.p, Head().p) < 0.001f && dist(head.p, view.p) < 0.001f, "turning does not move the head");
    XrProjectionView pv[2] = {}; pv[0].pose = pv[1].pose = view; XrLayerProjection layer = { T_LAYER_PROJECTION, nullptr, 0, g_stage, 2, pv };
    const XrLayerHeader* layers[] = { reinterpret_cast<XrLayerHeader*>(&layer) }; XrFrameEndInfo end = { 12, nullptr, g_time, 1, 1, layers };
    Fn<decltype(&EndFrame)>("xrEndFrame")(7, &end);
    CHECK(fabsf(yawDeg(g_submitted)) < 0.1f && dist(g_submitted.p, Head().p) < 0.001f && g_kind[g_submittedSpace] == REF_LOCAL, "headset gets the picture at the real head (yaw %.2f)", yawDeg(g_submitted));
    g_headYaw = 0.5236f; Run(1);   // look 30 degrees left
    view = View(); aim = Where(g_aim[1], g_stage);
    CHECK(fabsf(yawDeg(view) + 60) < 0.2f && fabsf(yawDeg(aim) + 90) < 0.2f, "looking around does not move the gun (view %.1f gun %.1f)", yawDeg(view), yawDeg(aim));
    Press('W', true); Run(2);
    Vec2 stick = Stick(STK, left); float way = yawDeg(view) + atan2f(-stick.x, stick.y) * 57.29578f;
    CHECK(fabsf(way + 90) < 0.5f, "W walks where the gun points, not where you look (%.1f)", way);
    Press('W', false); g_headYaw = 0; Run(10);
    CHECK(Stick(STK, left).y == 0, "letting go of W stops");
    Mouse(0, 400);
    aim = Where(g_aim[1], g_stage); CHECK(fabsf(pitchDeg(aim) + 20) < 0.1f && fabsf(pitchDeg(View())) < 0.1f, "mouse down lowers only the gun (%.1f)", pitchDeg(aim));
    Mouse(0, -400);

    Press(VK_LBUTTON, true); Run(1); XrStateFloat t = Float(TRIG, right);
    CHECK(t.current == 1 && t.changed && t.active && Float(TRIG, left).current == 0, "left click pulls the right trigger only");
    Press(VK_LBUTTON, false); Run(10); CHECK(Float(TRIG, right).current == 0, "released");
    Press(VK_SPACE, true); Press(VK_SPACE, false); Run(1); CHECK(Bool(PRIM, right), "a quick tap of Space still jumps"); Run(10); CHECK(!Bool(PRIM, right), "jump released");
    Press(VK_CONTROL, true); Run(2); CHECK(Stick(STK, right).y == -1, "Ctrl crouches"); Press(VK_CONTROL, false);
    Press('E', true); Run(2); CHECK(Bool(PRIM, left), "E uses"); Press('E', false);
    Press(VK_SHIFT, true); Run(1); bool first = Bool(STKCLICK, left); Run(15); CHECK(first && !Bool(STKCLICK, left), "Shift clicks the stick once"); Press(VK_SHIFT, false); Run(10);

    Press(VK_RBUTTON, true); Run(40); Pose eye = View(), sight = Where(g_grip[1], g_stage);
    Pose fromEye = Where(g_grip[1], g_viewSpace);
    CHECK(fabsf(fromEye.p.x - (0.032f - 0.013f)) < 0.01f && fabsf(dist(eye.p, sight.p) - sqrtf(0.019f * 0.019f + 0.15f * 0.15f + 0.09f * 0.09f)) < 0.01f, "right click brings the sight to the right eye (%.2f m)", dist(eye.p, sight.p)); Press(VK_RBUTTON, false); Run(40);

    // F6: the per gun tuning menu holds the gun at the eye, arrows change this gun's numbers, saved in kbm-vr-guns.ini
    DeleteFileW(L"kbm-vr-guns.ini"); KbmTest(6, 1, 0);
    auto tap = [](int vk, int times) { for (int i = 0; i < times; i++) { Press(vk, true); Run(1); Press(vk, false); Run(1); } };
    float atEye = dist(eye.p, sight.p);
    tap(VK_F6, 1); Run(40); Pose tuned = Where(g_grip[1], g_stage); float ahead0 = -Where(g_grip[1], g_viewSpace).p.z;
    CHECK(fabsf(dist(View().p, tuned.p) - atEye) < 0.005f, "F6 holds the gun at the eye without the mouse (%.3f m)", dist(View().p, tuned.p));
    tap(VK_RIGHT, 3); Run(40); Pose closer = Where(g_grip[1], g_stage);
    float nearer = ahead0 + Where(g_grip[1], g_viewSpace).p.z;
    CHECK(nearer > 0.02f && nearer < 0.04f, "Right on Distance brings the gun about 3 cm towards the eye (%.3f)", nearer);
    tap(VK_DOWN, 1); tap(VK_RIGHT, 5); Run(40); Pose higher = Where(g_grip[1], g_stage);
    CHECK(fabsf((higher.p.y - closer.p.y) - 0.005f) < 0.002f, "Height raises it 5 mm (%.4f)", higher.p.y - closer.p.y);
    wchar_t saved[64] = L""; GetPrivateProfileStringW(L"guns", L"mp_weapon_test", L"", saved, 64, L".\\kbm-vr-guns.ini");
    CHECK(wcscmp(saved, L"3, 5, 0, 0.00, 0.00") == 0, "kept per gun in kbm-vr-guns.ini (%ls)", saved);
    Press(VK_DOWN, true); Run(3); CHECK(!Bool(PRIM, left), "arrows do not reach the mod while tuning"); Press(VK_DOWN, false); Run(2);
    KbmTest(6, 0, 0); Run(40); Pose other = Where(g_grip[1], g_stage);
    CHECK(fabsf(dist(View().p, other.p) - atEye) < 0.005f, "another gun keeps its own numbers");
    KbmTest(6, 1, 0); tap(VK_BACK, 1); Run(40);
    CHECK(fabsf(dist(View().p, Where(g_grip[1], g_stage).p) - atEye) < 0.005f, "Backspace puts the gun back as it was");
    tap(VK_F6, 1); Run(40); CHECK(dist(View().p, Where(g_grip[1], g_stage).p) > atEye + 0.1f, "F6 again lowers the gun"); KbmTest(6, 0, 0); DeleteFileW(L"kbm-vr-guns.ini");

    // switches for all guns in the same menu: right mouse and Ctrl as toggles, endless ammo
    auto readIni = [](const wchar_t* key) { wchar_t t[16] = L""; GetPrivateProfileStringW(L"kbm", key, L"", t, 16, L".\\kbm-vr.ini"); return _wtoi(t); };
    float lowered = dist(View().p, Where(g_grip[1], g_stage).p);
    tap(VK_F6, 1); KbmTest(7, 3, 0); tap(VK_RIGHT, 1); KbmTest(7, 4, 0); tap(VK_RIGHT, 1); tap(VK_F6, 1); Run(40);
    CHECK(readIni(L"toggle_aim") == 1 && readIni(L"toggle_crouch") == 1, "the menu switches right mouse and Ctrl to toggle, saved");
    tap(VK_RBUTTON, 1); Run(40); float raised = dist(View().p, Where(g_grip[1], g_stage).p);
    tap(VK_RBUTTON, 1); Run(40); float down = dist(View().p, Where(g_grip[1], g_stage).p);
    CHECK(fabsf(raised - atEye) < 0.03f && fabsf(down - lowered) < 0.01f, "a click of right mouse raises the gun, the next lowers it (%.2f, %.2f m)", raised, down);
    tap(VK_CONTROL, 1); Run(5); bool crouched = Stick(STK, right).y == -1; tap(VK_CONTROL, 1); Run(5);
    CHECK(crouched && Stick(STK, right).y == 0, "a tap of Ctrl crouches, the next stands up");
    tap(VK_F6, 1); KbmTest(7, 3, 0); tap(VK_LEFT, 1); KbmTest(7, 4, 0); tap(VK_LEFT, 1); tap(VK_F6, 1); Run(40);
    Press(VK_CONTROL, true); Run(3); bool held = Stick(STK, right).y == -1; Press(VK_CONTROL, false); Run(5);
    CHECK(readIni(L"toggle_aim") == 0 && held && Stick(STK, right).y == 0, "and back to holding");
    int endless = readIni(L"endless_ammo"); tap(VK_F5, 1); Run(2); int flipped = readIni(L"endless_ammo"); tap(VK_F5, 1); Run(2);
    CHECK(flipped == 0 && readIni(L"endless_ammo") == 1, "F5 switches endless ammo off and on (%d, %d)", endless, flipped);

    // what the mod makes of it while the head sways: guns trail behind the hand by 0.065 s, their direction by 0.09 s
    Press(VK_RBUTTON, true); Run(60);
    for (int on = 0; on < 2; on++) {
        KbmTest(5, on, 0); Vec3 at = {}, dir = {}; float worst = 0, wrong = 0;
        for (int i = 0; i < 300; i++) {
            float before = g_lean; g_lean = 0.04f * sinf(i * 0.05f); KbmTest(2, i % 100 < 50 ? 12 : -12, 0); Frame();
            Pose g = Where(g_aim[1], g_stage), e = Where(g_viewSpace, g_stage); Vec3 d = fwd(g); (void)before;
            float a = 1 - expf(-0.011f / 0.065f), c = 1 - expf(-0.011f / 0.09f);
            if (!i) { at = g.p; dir = d; }
            at = { at.x + (g.p.x - at.x) * a, at.y + (g.p.y - at.y) * a, at.z + (g.p.z - at.z) * a };
            dir = { dir.x + (d.x - dir.x) * c, dir.y + (d.y - dir.y) * c, dir.z + (d.z - dir.z) * c };
            static float rest = 0; float away = dist(at, e.p); if (i == 99) rest = away;   // the eye and the gun keep their distance
            if (i >= 100) { worst = (std::max)(worst, fabsf(away - rest)); wrong = (std::max)(wrong, fabsf(wrapDeg(atan2f(-dir.x, -dir.z) * 57.29578f - yawDeg(e)))); }
        }
        if (on) CHECK(worst < 0.002f && wrong < 0.3f, "the gun stays with the eye while the head moves (%.1f mm, %.2f deg off)", worst * 1000, wrong);
        else printf("      without that it would be %.1f mm, %.2f deg off\n", worst * 1000, wrong);
    }
    KbmTest(5, 0, 0); g_lean = 0; Press(VK_RBUTTON, false); Run(40);

    // recentering empties the hands, so the gun is drawn again
    Press('Z', true); Run(5); Press('Z', false); bool again = false; Vec3 low = Where(g_grip[1], g_stage).p;
    for (int i = 0; i < 120; i++) { Frame(); if (Where(g_grip[1], g_stage).p.y > low.y + 0.1f && Float(SQZ, right).current > 0.5f) again = true; }
    CHECK(again, "recentering takes the gun back");

    // draw the primary: let go, reach over the shoulder, grab
    Press('1', true); Press('1', false); int edges = 0; bool was = false, behind = false;
    for (int i = 0; i < 60; i++) {
        Frame(); bool grip = Float(SQZ, right).current > 0.5f; Pose g = Where(g_grip[1], g_viewSpace);
        if (grip && !was) { edges++; if (edges == 2) behind = g.p.z > 0.1f && g.p.x > 0.1f; } was = grip;
    }
    CHECK(edges == 2 && behind && !was, "1 drops the gun and grabs behind the right shoulder (%d presses)", edges);

    // grenade: grab at the chest, release while moving forward
    Press('Q', true); Press('Q', false); was = false; bool grabbed = false, thrown = false; Vec3 v = {}, release = {};
    for (int i = 0; i < 90; i++) {
        Frame(); bool grip = Float(SQZ, left).current > 0.5f; Where(g_grip[0], g_viewSpace, &v); Pose g = Where(g_grip[0], g_viewSpace);
        if (grip && !was) grabbed = fabsf(g.p.y + 0.27f) < 0.05f; if (!grip && was) { thrown = true; release = v; } was = grip;
    }
    CHECK(grabbed && thrown && -release.z > 3 && release.y > 0.3f, "Q throws a grenade forward (%.1f m/s, up %.1f)", -release.z, release.y);
    Run(30); Press('G', true); Press('G', false); grabbed = thrown = false; was = false;
    for (int i = 0; i < 90; i++) { Frame(); bool grip = Float(SQZ, left).current > 0.5f; if (grip && !was) grabbed = true; if (!grip && was) thrown = true; was = grip; }
    CHECK(grabbed && thrown, "G throws one too");

    // reload: right B drops the magazine, the left hand grabs over the left shoulder, then closes again under the gun
    KbmTest(6, 2, 0); KbmTest(8, 1, 1); Run(30); Press('R', true); Press('R', false); bool ejected = false, pouch = false, gun = false, after = false; was = false; int grips = 0;
    for (int i = 0; i < 600; i++) {
        Frame(); bool grip = Float(SQZ, left).current > 0.5f; Pose l = Where(g_grip[0], g_viewSpace), r = Where(g_grip[1], g_viewSpace);
        if (i < 5 && Bool(SEC, right)) ejected = true;
        if (grip && !was) { grips++; pouch = l.p.x < -0.1f && l.p.z > 0; }   // behind the eyes, on the left
        if (grip) gun = dist(l.p, r.p) < 0.2f;
        was = grip; if (i > 560) after = after || grip || Bool(SEC, right);
    }
    KbmTest(8, 0, 0); KbmTest(6, 0, 0);
    CHECK(ejected && grips == 1 && pouch && gun && !after, "R drops the magazine, takes one over the left shoulder and puts it in under the gun (%d %d %d %d %d)", ejected, grips, pouch, gun, after);

    // the mod turns the gun by its own offset about the controller's sideways axis, together they must meet the mouse
    KbmTest(4, 5, -15); Run(2); aim = Where(g_aim[1], g_stage);
    float shot = pitchDeg({ mul(aim.q, { sinf(-15 / 2.f / 57.29578f), 0, 0, cosf(-15 / 2.f / 57.29578f) }), {} });
    CHECK(fabsf(shot) < 0.2f, "the gun fires where the mouse points despite the mod's tilt (%.1f)", shot);
    KbmTest(4, 2, -15); KbmTest(3, 1, 0); Run(3);
    Pose l = Where(g_grip[0], g_viewSpace), rr = Where(g_grip[1], g_viewSpace);
    CHECK(fabsf(dist(l.p, rr.p) - 1.7f) < 0.01f && l.p.x < -0.8f && Float(TRIG, left).current == 1 && Float(TRIG, right).current == 1 && Float(SQZ, left).current == 1,
          "arms go out with both triggers for the arm span step (%.2f m)", dist(l.p, rr.p));
    KbmTest(4, 5, 0); KbmTest(3, 0, 0); Run(5); CHECK(Float(TRIG, left).current == 0, "and come back");

    // turning must not stretch the rotations: far from the middle of the map the game turns a hair into centimetres
    float worst = 0; for (int i = 0; i < 1500; i++) { Mouse(i % 7 * 3 - 8, 0); Quat a = View().q, b = Where(g_aim[1], g_stage).q; for (Quat q : { a, b }) worst = (std::max)(worst, fabsf(float(sqrt(double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w) - 1))); }
    CHECK(worst < 2e-7f, "rotations keep their length over 1500 turns (off by %.1e)", worst);

    KbmTest(3, 0, 1);   // in a Titan
    auto apart = [](float a, float b) { return remainderf(a - b, 360); };
    float before = yawDeg(View()), gunBefore = yawDeg(Where(g_aim[1], g_stage)); KbmTest(2, 200, 0); Run(1);
    CHECK(apart(yawDeg(View()), before) < -5 && fabsf(apart(yawDeg(Where(g_aim[1], g_stage)), gunBefore) - apart(yawDeg(View()), before)) < 0.5f && Stick(STK, right).x == 0, "in a Titan the mouse turns view and gun at once too (%.1f)", apart(yawDeg(View()), before));
    auto push = [&] { Vec2 s = Stick(STK, left); return sqrtf(s.x * s.x + s.y * s.y); };
    Press('W', true); Run(2); float walk = push(); Press(VK_SHIFT, true); Run(2); Press(VK_SHIFT, false); Run(2); float runs = push();
    Press('W', false); Run(2); Press('W', true); Run(2); float walk2 = push(); Press('W', false); Run(2);
    CHECK(walk > 0.4f && walk < 0.7f && runs > 0.99f && fabsf(walk2 - walk) < 0.01f, "a Titan walks, runs after Shift, walks again after a stop (%.2f, %.2f, %.2f)", walk, runs, walk2);
    Run(30); float rest = Where(g_grip[0], g_viewSpace).p.y; Press('Q', true); Run(40);
    CHECK(Float(TRIG, left).current == 1 && Where(g_grip[0], g_viewSpace).p.y - rest > 0.2f, "Titan Q swipes up with the left trigger held"); Press('Q', false); Run(12); CHECK(Float(TRIG, left).current == 0, "and lets go");

    KbmTest(3, 1, 0); Run(2); before = yawDeg(View()); float beforeAim = yawDeg(Where(g_aim[1], g_stage)); Mouse(200, 0);
    float moved = apart(yawDeg(Where(g_aim[1], g_stage)), beforeAim);
    CHECK(fabsf(yawDeg(View()) - before) < 0.1f && moved < -4, "in menus the mouse moves only the pointer (%.1f)", moved);
    KbmTest(1, VK_F8, 1); KbmTest(1, VK_F8, 0); Run(2); Where(g_aim[1], g_stage, nullptr, &flags);
    CHECK(flags == 0, "F8 hands control back to the real controllers");

    // keys the mod posts to the game must be tellable from real ones
    static int posted = -1;
    WNDCLASSW c = {}; c.lpszClassName = L"KbmTestWindow"; c.hInstance = GetModuleHandleW(nullptr);
    c.lpfnWndProc = [](HWND w, UINT m, WPARAM a, LPARAM l) -> LRESULT {
        if (m == WM_KEYDOWN) { INPUT_MESSAGE_SOURCE src = {}; posted = GetCurrentInputMessageSource(&src) && src.originId != IMO_UNAVAILABLE; return 0; }
        return DefWindowProcW(w, m, a, l);
    };
    RegisterClassW(&c); HWND w = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 10, 10, nullptr, nullptr, c.hInstance, nullptr);
    PostMessageW(w, WM_KEYDOWN, VK_SPACE, 0x390001); MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
    CHECK(posted == 0, "key messages the mod posts are let through");
    printf("\n%s\n", g_failed ? "SOME CHECKS FAILED" : "all checks passed");
    return g_failed;
}
