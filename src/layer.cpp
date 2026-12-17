// Mouse and keyboard for Titanfall 2 VR.
// An OpenXR API layer that sits between the VR mod and the headset runtime. It
//   - reports virtual Touch controllers driven by the mouse and keyboard,
//   - turns the player by rotating the whole tracking space with the mouse, as if you turned your chair,
//   - plays the mod's hand gestures (draw, grenade, punch, Titan swipes) when a key is pressed.
// The headset still tracks your head normally. Nothing in the game or the VR mod is modified.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "xr_min.h"

// ---------- math ----------
static const float PI = 3.14159265f;
static float rad(float d) { return d * PI / 180; }
static float deg(float r) { return r * 180 / PI; }
static Quat mul(Quat a, Quat b) {
    return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
             a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static float Length(Vec3 v) { return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
static Quat conj(Quat q) { return { -q.x, -q.y, -q.z, q.w }; }
static Vec3 operator+(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 operator-(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 operator*(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static Vec3 rot(Quat q, Vec3 v) {
    Quat r = mul(mul(q, { v.x, v.y, v.z, 0 }), conj(q));
    return { r.x, r.y, r.z };
}
static Pose mul(Pose a, Pose b) { return { mul(a.q, b.q), a.p + rot(a.q, b.p) }; }
static Pose inv(Pose a) { Quat c = conj(a.q); return { c, rot(c, a.p) * -1.f }; }
static Quat rotY(float r) { return { 0, sinf(r / 2), 0, cosf(r / 2) }; }
static Quat rotZ(float r) { return { 0, 0, sinf(r / 2), cosf(r / 2) }; }
static Quat rotX(float r) { return { sinf(r / 2), 0, 0, cosf(r / 2) }; }
static float yawOf(Quat q) { Vec3 f = rot(q, { 0, 0, -1 }); return atan2f(-f.x, -f.z); }
static float wrap(float a) { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; }
// The game multiplies rotations with places thousands of units from the middle of the map: a length off by 0.0003 puts the gun centimetres beside the eye.
static Quat Normal(Quat q) { float n = 1 / sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); return { q.x * n, q.y * n, q.z * n, q.w * n }; }
static Pose Normal(Pose p) { return { Normal(p.q), p.p }; }
static const Pose IDENTITY = { { 0, 0, 0, 1 }, { 0, 0, 0 } };
static double now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER v; QueryPerformanceFrequency(&v); return v; }();
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return double(c.QuadPart) / f.QuadPart;
}

// ---------- files ----------
static HMODULE g_module;
static std::wstring g_dir, g_ini;
static bool g_enabled = false;         // only inside the game, the mod also starts helper programs
static std::mutex g_logMutex;
static void Log(const char* format, ...) {
    if (!g_enabled) return;
    std::lock_guard<std::mutex> lock(g_logMutex);
    static FILE* file = _wfsopen((g_dir + L"\\kbm-vr.log").c_str(), L"w", _SH_DENYWR);
    if (!file) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(file, "%02d:%02d:%02d.%03d  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list args; va_start(args, format); vfprintf(file, format, args); va_end(args);
    fputc('\n', file); fflush(file);
}

struct Config {
    float sensitivity = 0.05f, adsScale = 0.6f, menuScale = 0.6f;
    float gunPitch = 0, gunYaw = 0, gripAngle = 60;
    bool invertY = false, moveFollowsAim = true;
    Vec3 hip = { 0.14f, -0.22f, 0.36f }, ads = {}, left = { -0.20f, -0.32f, 0.25f };
    Vec3 shoulder = { 0.18f, -0.06f, -0.12f }, hipLeft = { -0.20f, -0.62f, 0.05f }, hipRight = { 0.20f, -0.62f, 0.05f };
    Vec3 chest = { 0.12f, -0.30f, 0.05f }, brow = { -0.06f, 0.06f, 0.12f };
    float throwPitch = 12, swipe = 0.28f, armSpan = 1.70f, aimEye = 0.032f; int twoHands = 1; bool toggleAim = false, toggleCrouch = false, endless = true; int handReload = 1; Vec3 magPouch = { -0.17f, -0.02f, -0.08f }, magWell = { 0.0f, -0.07f, 0.12f }; float reloadSlow = 1, reloadTilt = 0, reloadSide = 0; float steady = 1; Vec3 fore = {}, bolt = { 0.040f, 0.105f, 0.100f }; float titanWalk = 0.52f; bool titanDirect = true; float neck = 0.09f; float boltPull = 0.20f, boltTurn = 90, boltSlow = 1, boltHold = 0.06f, boltTurnTime = 0.12f, boltPullTime = 0.14f, boltRest = 0; float eyeTo[4] = { 0.25f, 0.075f, 0.42f, 0.30f };
} g_cfg;

static float IniFloat(const wchar_t* key, float fallback) {
    wchar_t text[64];
    GetPrivateProfileStringW(L"kbm", key, L"", text, 64, g_ini.c_str());
    return text[0] ? float(_wtof(text)) : fallback;
}
static Vec3 IniVec(const wchar_t* key, Vec3 fallback) {
    wchar_t text[96];
    GetPrivateProfileStringW(L"kbm", key, L"", text, 96, g_ini.c_str());
    Vec3 v;
    return swscanf_s(text, L"%f , %f , %f", &v.x, &v.y, &v.z) == 3 ? v : fallback;
}
static void LoadConfig() {
    Config c;
    c.sensitivity = IniFloat(L"sensitivity", c.sensitivity);
    c.adsScale = IniFloat(L"ads_sensitivity_scale", c.adsScale);
    c.menuScale = IniFloat(L"menu_sensitivity_scale", c.menuScale);
    c.gunPitch = IniFloat(L"gun_pitch", c.gunPitch);
    c.gunYaw = IniFloat(L"gun_yaw", c.gunYaw);
    c.gripAngle = IniFloat(L"grip_angle", c.gripAngle);
    c.invertY = IniFloat(L"invert_y", 0) != 0;
    c.moveFollowsAim = IniFloat(L"move_follows_aim", 1) != 0;
    c.hip = IniVec(L"gun_hip", c.hip); c.ads = IniVec(L"gun_aim", c.ads); c.aimEye = IniFloat(L"aim_eye", c.aimEye); c.twoHands = int(IniFloat(L"two_hands", 1)); c.toggleAim = IniFloat(L"toggle_aim", 0) != 0; c.toggleCrouch = IniFloat(L"toggle_crouch", 0) != 0; c.endless = IniFloat(L"endless_ammo", 1) != 0; c.handReload = int(IniFloat(L"hand_reload", 1)); c.magPouch = IniVec(L"reload_pouch", c.magPouch); c.magWell = IniVec(L"reload_well", c.magWell); c.reloadSlow = (std::max)(IniFloat(L"reload_slow", 1), 0.2f); c.reloadTilt = IniFloat(L"reload_tilt", 0); c.reloadSide = IniFloat(L"reload_side", 0); c.steady = IniFloat(L"cancel_gun_lag", c.steady); c.fore = IniVec(L"left_on_gun", c.fore); c.bolt = IniVec(L"bolt", c.bolt); c.neck = IniFloat(L"neck", c.neck); c.titanWalk = IniFloat(L"titan_walk", c.titanWalk); c.titanDirect = IniFloat(L"titan_direct_aim", c.titanDirect) != 0; c.boltPull = IniFloat(L"bolt_pull", c.boltPull); c.boltTurn = IniFloat(L"bolt_turn", c.boltTurn); c.boltSlow = IniFloat(L"bolt_slow", c.boltSlow); c.boltHold = IniFloat(L"bolt_hold", c.boltHold); c.boltTurnTime = IniFloat(L"bolt_turn_time", c.boltTurnTime); c.boltPullTime = IniFloat(L"bolt_pull_time", c.boltPullTime); c.boltRest = IniFloat(L"bolt_rest", c.boltRest);
    c.eyeTo[0] = IniFloat(L"eye_to_sights", c.eyeTo[0]); c.eyeTo[1] = IniFloat(L"eye_to_scope", c.eyeTo[1]); c.eyeTo[2] = IniFloat(L"eye_to_pistol", c.eyeTo[2]); c.eyeTo[3] = IniFloat(L"eye_to_launcher", c.eyeTo[3]); c.left = IniVec(L"left_hand", c.left);
    c.shoulder = IniVec(L"holster_shoulder", c.shoulder); c.hipLeft = IniVec(L"holster_left_hip", c.hipLeft);
    c.hipRight = IniVec(L"holster_right_hip", c.hipRight); c.chest = IniVec(L"chest", c.chest); c.brow = IniVec(L"brow", c.brow);
    c.throwPitch = IniFloat(L"throw_pitch", c.throwPitch); c.swipe = IniFloat(L"titan_swipe", c.swipe); c.armSpan = IniFloat(L"arm_span", c.armSpan);
    g_cfg = c;
}
static void SaveTuning() {
    wchar_t text[32];
    swprintf_s(text, L"%.1f", g_cfg.gunPitch); WritePrivateProfileStringW(L"kbm", L"gun_pitch", text, g_ini.c_str());
    swprintf_s(text, L"%.1f", g_cfg.gunYaw); WritePrivateProfileStringW(L"kbm", L"gun_yaw", text, g_ini.c_str());
    swprintf_s(text, L"%.3f, %.3f, %.3f", g_cfg.ads.x, g_cfg.ads.y, g_cfg.ads.z); WritePrivateProfileStringW(L"kbm", L"gun_aim", text, g_ini.c_str());
    Log("gun_pitch=%.1f gun_yaw=%.1f gun_aim=%.3f, %.3f, %.3f", g_cfg.gunPitch, g_cfg.gunYaw, g_cfg.ads.x, g_cfg.ads.y, g_cfg.ads.z);
}
// ---------- per gun tuning: F6 opens a menu, kbm-vr-guns.ini keeps the numbers per gun and optic ----------
struct Tune { float closer = 0, up = 0, right = 0, pitch = 0, yaw = 0; };   // cm, mm, mm, degrees, degrees
static Tune g_tune; static std::string g_gunKey; static bool g_tuning = false; static int g_tuneRow = 0; static std::wstring g_states;
static std::wstring GunsIni() { return g_dir + L"\\kbm-vr-guns.ini"; }
static std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
static bool HaveGunKey() { return !g_gunKey.empty() && g_gunKey != "-"; }
// sight positions tuned with F6 through a whole campaign run (2026-12-16): cm closer, mm up, mm right.
// bin\kbm-vr-guns.ini, written by the F6 menu, overrides these.
static const struct { const char* gun; Tune tune; } BUILT_IN[] = {
    { "mp_weapon_dmr+threat_scope", { -9, 0, 0 } }, { "mp_weapon_lmg+aog", { -1, 1, -1 } },
    { "mp_weapon_g2+redline_sight", { -8, 0, 0 } }, { "mp_weapon_epg", { 0, -5, 0 } },
    { "mp_weapon_vinson+hcog", { -18, 0, 0 } }, { "mp_weapon_rspn101+hcog", { -18, 0, 0 } },
    { "mp_weapon_hemlok_smg+holosight", { -18, 0, 0 } }, { "mp_weapon_shotgun", { -10, 0, 0 } },
    { "mp_weapon_hemlok+hcog", { -18, 0, 0 } }, { "mp_weapon_dmr", { -2, 1, 0 } },
    { "mp_weapon_vinson", { -20, -4, 0 } }, { "mp_weapon_smr", { 8, -49, 30 } },
    { "mp_weapon_rocket_launcher", { 18, 0, 0 } }, { "mp_weapon_lmg", { -5, 2, 0 } },
    { "mp_weapon_r97+holosight", { -18, 3, 0 } }, { "mp_weapon_sniper", { -3, 1, 0 } },
    { "mp_weapon_alternator_smg", { -18, 0, 0 } }, { "mp_weapon_mgl", { -18, -100, 30 } },
    { "mp_weapon_car+holosight", { -18, 3, -1 } }, { "mp_weapon_lstar", { -5, -3, 0 } },
    { "mp_weapon_lmg+holosight", { -18, 3, 0 } }, { "mp_weapon_g2", { -2, -6, 0 } },
    { "mp_weapon_shotgun_pistol", { -18, 0, 0 } }, { "mp_weapon_car", { -18, -5, 0 } },
    { "mp_weapon_rspn101", { 0, -8, 0 } }, { "mp_weapon_autopistol", { 0, -2, 0 } },
    { "mp_weapon_wingman", { 0, -4, 0 } }, { "mp_weapon_arc_launcher", { 0, -250, 150 } },
    { "mp_weapon_doubletake", { -40, -9, 29 } }, { "mp_weapon_hemlok_smg+threat_scope", { 0, -8, 0 } },
};
static Tune BuiltInTune() {
    for (const auto& b : BUILT_IN) if (g_gunKey == b.gun) return b.tune;
    return {};
}
static bool SameTune(const Tune& a, const Tune& b) { return a.closer == b.closer && a.up == b.up && a.right == b.right && fabsf(a.pitch - b.pitch) < 0.05f && fabsf(a.yaw - b.yaw) < 0.05f; }
static void LoadTune() {
    Tune t = BuiltInTune(); wchar_t text[96] = L"";
    if (HaveGunKey()) GetPrivateProfileStringW(L"guns", Wide(g_gunKey).c_str(), L"", text, 96, GunsIni().c_str());
    swscanf_s(text, L"%f , %f , %f , %f , %f", &t.closer, &t.up, &t.right, &t.pitch, &t.yaw);
    g_tune = t;
}
static void SaveTune() {
    if (!HaveGunKey()) return;
    const Tune& t = g_tune; wchar_t text[96];
    swprintf_s(text, L"%.0f, %.0f, %.0f, %.2f, %.2f", t.closer, t.up, t.right, t.pitch, t.yaw);
    bool none = SameTune(t, BuiltInTune());   // only changes from the built in numbers are written
    WritePrivateProfileStringW(L"guns", Wide(g_gunKey).c_str(), none ? nullptr : text, GunsIni().c_str());
}
static const int TUNE_ROWS = 6; static std::string g_notice; static double g_noticeUntil = 0;
static std::string TuneText() {   // what the companion shows in front of you, empty while the menu is shut
    if (!g_tuning) return now() < g_noticeUntil ? g_notice + "\n" : "";
    std::string gun = HaveGunKey() ? g_gunKey : "no gun in hand";
    if (gun.rfind("mp_weapon_", 0) == 0) gun = gun.substr(10);
    size_t plus = gun.find('+'); if (plus != std::string::npos) gun = gun.substr(0, plus) + " with " + gun.substr(plus + 1);
    const Tune& t = g_tune; char rows[TUNE_ROWS][64];
    auto amount = [](float v, const char* plus, const char* minus, const char* unit, bool tenth) {
        char b[48]; if (fabsf(v) < (tenth ? 0.005f : 0.5f)) return std::string("as it was");
        sprintf_s(b, tenth ? "%.2f %s %s" : "%.0f %s %s", fabsf(v), unit, v > 0 ? plus : minus); return std::string(b); };
    sprintf_s(rows[0], "Distance: eye %s", amount(t.closer, "closer", "further", "cm", false).c_str());
    sprintf_s(rows[1], "Height: sight %s", amount(t.up, "higher", "lower", "mm", false).c_str());
    sprintf_s(rows[2], "Side: sight %s", amount(t.right, "right", "left", "mm", false).c_str());
    sprintf_s(rows[3], "All guns - right mouse aims: %s", g_cfg.toggleAim ? "toggle" : "hold");
    sprintf_s(rows[4], "All guns - Ctrl crouches: %s", g_cfg.toggleCrouch ? "toggle" : "hold");
    sprintf_s(rows[5], "Endless ammo (F5): %s", g_cfg.endless ? "on" : "off");
    std::string s = "TUNING " + gun + (HaveGunKey() ? " - kept as its default" : "") + "\n";
    for (int i = 0; i < TUNE_ROWS; i++) s += std::string(i == g_tuneRow ? "> " : "   ") + rows[i] + (i == g_tuneRow ? " <" : "") + "\n";
    return s + "Up/Down pick, Left/Right change, Backspace reset, F6 done\n";
}
// a point of the gun, from the hand, in the heading's frame (x right, y up, z ahead), the gun raised by pitch and turned right by yaw
static Vec3 Turned(Vec3 v, float pitch, float yaw) {
    float c = cosf(pitch), s = sinf(pitch); Vec3 p = { v.x, v.y * c + v.z * s, v.z * c - v.y * s };
    float cy = cosf(yaw), sy = sinf(yaw); return { p.x * cy + p.z * sy, p.y, p.z * cy - p.x * sy };
}
static void WriteState(const wchar_t* name, const std::string& s) {
    if (g_states.empty()) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, (g_states + L"\\" + name).c_str(), L"wb") == 0 && f) { fwrite(s.data(), 1, s.size(), f); fclose(f); }
}
static void ShowTune() { WriteState(L"tune.txt", TuneText()); }
// the companion keeps the guns full while this says 1
static void ShowAmmo() { WriteState(L"ammo.txt", g_cfg.endless ? "1" : "0"); }
static void Notice(const std::string& text) { g_notice = text; g_noticeUntil = now() + 2.5; ShowTune(); }
static void SaveSwitch(const wchar_t* key, bool on) { WritePrivateProfileStringW(L"kbm", key, on ? L"1" : L"0", g_ini.c_str()); }

static std::string ReadText(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::string s(65536, 0); DWORD n = 0;
    ReadFile(h, &s[0], DWORD(s.size()), &n, nullptr); CloseHandle(h);
    s.resize(n); return s;
}
static uint64_t FileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    return GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d) ? (uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime) : 0;
}

// ---------- shared state ----------
enum { LEFT, RIGHT };
enum Part { TRIGGER, SQUEEZE, STICK, STICK_CLICK, PRIMARY, SECONDARY, MENU, TRIGGER_TOUCH, PRIMARY_TOUCH, SECONDARY_TOUCH, STICK_TOUCH, GRIP_POSE, AIM_POSE, PART_COUNT, UNKNOWN };

struct HandFrame { Vec3 offset, velocity; float pitch, yaw; bool gun; };   // offset: right, up, forward of the head along the aim heading
struct Frame { XrTime time; Pose m; float heading; HandFrame hand[2]; Quat straighten; bool led; Pose gun; };   // gun: where the right controller goes to undo the mod's smoothing
struct Snapshot { float value[2][PART_COUNT]; Vec2 stick[2]; };

static std::mutex g_mutex;             // everything below
static bool g_active = true;           // F8 turns the virtual controllers off and on
static bool g_menuOverride = false;    // F7
static bool g_menu = true, g_titan = false, g_dead = false; static int g_gunHeld = -1, g_gunSlot = -1;   // from the companion script
static bool g_haveScripts = false; static int g_startup = 5;   // the mod measures your arm span at step 2
static bool g_toggleGrip = false; static float g_turnSpeed = 210, g_gunTilt = 0;
static const Vec3 USUAL_SIGHT = { 0.013f, 0.150f, 0.16f };
static Vec3 g_pickup = {};   // gun within reach, from the eyes and where the head faces: right, up, forward
static double g_reaching = 0; static float g_reachYaw = 0, g_reachPitch = 0;
static Quat g_straighten = { 0, 0, 0, 1 };   // turns the controller so that the barrel ends up where the mouse points
static Quat g_unroll = { 0, 0, 0, 1 };   // undoes how the game rolls the gun in the hands right now
static Vec3 g_fore = {};     // where the left controller goes on the held gun, from the right one. Zeros when unknown.
static Vec3 g_eyes[2] = { { -0.032f, 0, 0 }, { 0.032f, 0, 0 } };   // from the middle of the head, as the headset reports them
static int g_weight = 1;     // of the held gun in the mod: 0 light, 1 normal, 2 heavy
static int g_sightKind = 0;  // 0 rifle sights, 1 scope, 2 pistol, 3 shoulder launcher
static bool g_supporting = false; static double g_supportSince = 0;
static Vec3 g_sight = USUAL_SIGHT;   // the held gun's sight seen from the controller: right, up, forward
                                  // turn speed and tilt are from the mod's saved settings
static bool g_focus = false, g_testing = false, g_sim = false;   // sim: test runs, leaves the real mouse and keyboard alone
static bool g_down[256]; static double g_pressed[256]; static std::deque<int> g_presses;
static double g_mouseX, g_mouseY;
static HWND g_window; static std::map<HWND, WNDPROC> g_procs;

static Pose g_m = IDENTITY;            // real tracking space to the space the game sees
static bool g_centered = false;
static float g_center = 0, g_pitch = 0, g_pendingTurn = 0;
static float g_menuYaw = 0, g_menuPitch = 0, g_menuBase = 0; static bool g_wasMenu = false;
static std::deque<Frame> g_frames;
static double g_lastFrame = 0;
static Snapshot g_input = {}, g_synced = {}, g_previous = {}; static bool g_force[2][PART_COUNT];   // g_force: buttons held by test runs
static XrTime g_changeTime = 1;
static XrTime g_lastDisplay = 0;

// ---------- hand gestures ----------
struct Step { float seconds; Vec3 to; int grip; int trigger; bool accelerate; };   // grip and trigger: -1 keeps
struct Hand {
    std::deque<Step> steps; double started = 0; Vec3 from = {}, at = {}; bool placed = false;
    bool grip = false, trigger = false; int slotAfter = -1;
};
static Hand g_hand[2];
static bool g_holdGun = false;         // grip held for the gun when the mod's grip mode is Hold
static double g_drawn = -9;             // when the last gun was asked for
static bool g_titanFollows = true;      // the mod's "HMD steering": without it the cockpit would not come along
static double g_seatAt = 0; static Vec3 g_seat = {}; static bool g_seated = false;   // the axis the mod turns a Titan's cockpit about: the neck at the last recentering
static double g_redraw = 0;             // when to take the gun back: the mod empties the hands whenever it recenters
static int g_swipe = -1;               // Titan ability key being held

static void Queue(int hand, float seconds, Vec3 to, int grip = -1, int trigger = -1, bool accelerate = false) {
    Hand& h = g_hand[hand];
    if (h.steps.empty()) { h.started = now(); h.from = h.at; }
    h.steps.push_back({ seconds, to, grip, trigger, accelerate });
}
static Vec3 AimDirection(float pitchDegrees) { float p = g_pitch + rad(pitchDegrees); return { 0, sinf(p), cosf(p) }; }

// walks the queued steps, then eases back to the rest position
static void MoveHand(int hand, Vec3 rest, double t, float dt) {
    Hand& h = g_hand[hand];
    if (!h.placed) { h.at = rest; h.placed = true; }
    while (!h.steps.empty()) {
        Step& s = h.steps.front();
        if (s.grip >= 0) h.grip = s.grip != 0;
        if (s.trigger >= 0) h.trigger = s.trigger != 0;
        float k = s.seconds > 0 ? float((t - h.started) / s.seconds) : 1;
        if (k < 1) {
            k = s.accelerate ? k * k : k * k * (3 - 2 * k);
            h.at = h.from + (s.to - h.from) * k;
            return;
        }
        h.at = h.from = s.to; h.started += s.seconds;
        h.steps.pop_front();
    }
    h.at = h.at + (rest - h.at) * (1 - expf(-dt * 22));
}

// takes the left hand off the gun, before whatever it does next
static void LetGo() {
    if (!g_supporting) return;
    g_supporting = false; Hand& h = g_hand[LEFT]; h.steps.clear();
    if (g_toggleGrip) { Queue(LEFT, 0.06f, h.at, 1); Queue(LEFT, 0.04f, h.at, 0); } else Queue(LEFT, 0.04f, h.at, 0);
    Log("left hand off the gun");
}
// the mod holsters a released gun and draws from over the shoulder or at the hips
static void DrawGun(int slot) {
    Hand& h = g_hand[RIGHT];
    if (!h.steps.empty() || g_titan) return;
    Vec3 holster = slot == 1 ? g_cfg.hipLeft : slot == 3 ? g_cfg.hipRight : g_cfg.shoulder;
    bool release = g_gunHeld != 0;
    if (g_toggleGrip) {
        if (release) { Queue(RIGHT, 0.06f, h.at, 1); Queue(RIGHT, 0.06f, h.at, 0); }
        Queue(RIGHT, 0.12f, holster, 0); Queue(RIGHT, 0.10f, holster, 1); Queue(RIGHT, 0.08f, holster, 0);
        g_holdGun = false;
    } else {
        Queue(RIGHT, 0.08f, h.at, 0); Queue(RIGHT, 0.12f, holster, 0); Queue(RIGHT, 0.14f, holster, 1);
        g_holdGun = true;
    }
    g_drawn = now();
    Log("draw slot %d toggle=%d release=%d", slot, g_toggleGrip, release);
}
// after a shot from a gun with a bolt the left hand pulls it back and pushes it forward again
static double g_bolt = 0;                // since when
static const float BOLT_REACH = 0.12f, BOLT_OPEN = 0.05f;
static bool g_boltGun = false, g_boltDue = false; static int g_clip = 0, g_shots = 0; static double g_dry = 0;   // the gun in hand, from the script
static void WorkBolt() {
    if (g_titan || g_bolt || !g_gunHeld || now() - g_drawn < 1 || !g_hand[RIGHT].steps.empty() || (!g_supporting && !g_hand[LEFT].steps.empty())) return;
    LetGo(); g_bolt = now(); Log("bolt");
}
// where the hand is on the gun t seconds into that, and whether it is closed. False once it is done.
// The handle swings up about the barrel, goes back, forward and down again.
static bool BoltHand(float t, Vec3& at, bool& closed) {
    const float axisX = -0.026f, axisY = 0.108f;
    float x = g_cfg.bolt.x - axisX, y = g_cfg.bolt.y - axisY, radius = sqrtf(x * x + y * y), low = atan2f(y, x);
    auto part = [&](float length) { float k = (std::min)((std::max)(t / length, 0.f), 1.f); t -= length; return k; };
    part(BOLT_REACH); closed = t > 0; part(g_cfg.boltHold);
    float up = part(g_cfg.boltTurnTime); part(g_cfg.boltRest); float back = part(g_cfg.boltPullTime); part(g_cfg.boltRest); float forward = part(g_cfg.boltPullTime); part(g_cfg.boltRest); float down = part(g_cfg.boltTurnTime); part(g_cfg.boltRest);
    if (t > 0) closed = false;
    float angle = low + (rad(g_cfg.boltTurn) - low) * (up - down);
    at = { axisX + radius * cosf(angle), axisY + radius * sinf(angle), g_cfg.bolt.z - g_cfg.boltPull * (back - forward) };
    return t < BOLT_OPEN;
}
// R plays the mod's own hand reload: right B drops the magazine, the left hand takes one from over the left shoulder,
// then slides it along under the gun until the mod's highlight goes out (the magazine lines up with the well, wherever
// that is on this gun) and pushes it up until the mod says it is in. The companion reports that state (reload.txt).
static double g_reload = 0;   // since when
static bool g_ejecting = false;   // right B held for that
static float g_reloadTurn = 0;      // how far the left hand is tilted forward for the magazine well, 0 to 1
static bool g_magOut = false, g_magLit = false; static int g_magClip = -1;   // from the companion
enum ReloadStep { R_EJECT, R_TO_POUCH, R_TAKE, R_TO_GUN, R_SCAN, R_PUSH, R_LET_GO, R_BACK };
static int g_reloadStep = R_EJECT; static double g_stepSince = 0; static Vec3 g_stepFrom = {}; static Vec3 g_well = {}; static float g_pushed = 0; static bool g_sawLit = false;
// the search goes along under the gun at three heights (up, forward from the right controller, metres)
static const float SCAN_PATH[][2] = { { -0.13f, 0.24f }, { -0.13f, -0.20f }, { -0.20f, -0.20f }, { -0.20f, 0.24f }, { -0.07f, 0.24f }, { -0.07f, -0.20f } };
static const int SCAN_POINTS = sizeof(SCAN_PATH) / sizeof(SCAN_PATH[0]);
static const float SCAN_SPEED = 0.30f, PUSH_SPEED = 0.30f, PUSH_MOST = 0.12f;
// guns the hand reload is proven on, and how far left (m) of the middle the hand searches for their magazine well
struct ReloadGun { const char* name; float side; };
static const ReloadGun RELOAD_GUNS[] = { { "mp_weapon_rspn101", 0 }, { "mp_weapon_vinson", 0 }, { "mp_weapon_hemlok", 0 }, { "mp_weapon_hemlok_smg", 0 }, { "mp_weapon_lmg", 0 }, { "mp_weapon_dmr", 0 },
    { "mp_weapon_semipistol", -0.04f }, { "mp_weapon_shotgun", -0.04f }, { "mp_weapon_car", -0.04f }, { "mp_weapon_r97", -0.04f }, { "mp_weapon_alternator_smg", -0.04f } };
static const char* NO_HAND_RELOAD[] = { "mp_weapon_sniper", "mp_weapon_wingman", "mp_weapon_wingman_n", "mp_weapon_doubletake", "mp_weapon_lstar" };   // no magazine that drops, or no well found
static float g_reloadSideGun = 0;
static const ReloadGun* ProvenReload() {
    std::string gun = g_gunKey.substr(0, g_gunKey.find('+'));
    for (const ReloadGun& r : RELOAD_GUNS) if (gun == r.name) return &r;
    return nullptr;
}
static Vec3 ScanPoint(float travelled, bool& end) {   // that far along the search
    for (int i = 0; i + 1 < SCAN_POINTS; i++) {
        float dy = SCAN_PATH[i + 1][0] - SCAN_PATH[i][0], dz = SCAN_PATH[i + 1][1] - SCAN_PATH[i][1], length = sqrtf(dy * dy + dz * dz);
        if (travelled <= length) { float k = travelled / length; end = false; return { g_cfg.reloadSide + g_reloadSideGun, SCAN_PATH[i][0] + dy * k, SCAN_PATH[i][1] + dz * k }; }
        travelled -= length;
    }
    end = true; return { g_cfg.reloadSide + g_reloadSideGun, SCAN_PATH[SCAN_POINTS - 1][0], SCAN_PATH[SCAN_POINTS - 1][1] };
}
// hand_reload=1: only guns it was seen to work with in the test game (2026-12-15), 2: every gun, 0: none
static bool HandReloads() {
    std::string gun = g_gunKey.substr(0, g_gunKey.find('+'));
    for (const char* n : NO_HAND_RELOAD) if (gun == n) return false;
    if (g_cfg.handReload >= 2) return true;
    return g_cfg.handReload == 1 && ProvenReload();
}
static void StartReload() {
    if (g_titan || g_reload || g_bolt || !g_gunHeld || g_sightKind == 3 || !g_hand[RIGHT].steps.empty()) return;
    LetGo(); g_hand[LEFT].steps.clear(); g_reload = g_stepSince = now(); g_reloadStep = R_EJECT; g_stepFrom = g_hand[LEFT].at; g_sawLit = false; g_pushed = 0;
    const ReloadGun* r = ProvenReload(); g_reloadSideGun = r ? r->side : -0.04f;   // most other guns found theirs 4 cm left
    Log("hand reload");
}
static bool PickupNear() { return !g_titan && (g_pickup.x || g_pickup.y || g_pickup.z); }
// puts the gun away and grabs the one lying there, or else whatever you are aiming at
static void PickUp(float headYaw) {   // of the head against the hands' heading
    Hand& h = g_hand[RIGHT];
    if (!h.steps.empty() || g_titan) return;
    Vec3 reach = Vec3{ 0.05f, -0.15f, 0 } + AimDirection(0) * 0.5f;
    g_reachYaw = 0; g_reachPitch = g_pitch;
    if (PickupNear()) {
        float c = cosf(headYaw), s = sinf(headYaw);
        Vec3 to = { g_pickup.x * c - g_pickup.z * s, g_pickup.y, g_pickup.z * c + g_pickup.x * s };
        float length = sqrtf(to.x * to.x + to.y * to.y + to.z * to.z);
        reach = to * ((std::min)(1.5f, (std::max)(length - 0.25f, 0.1f)) / length);
        g_reachYaw = atan2f(-to.x, to.z); g_reachPitch = asinf(to.y / length);
    }
    if (g_toggleGrip) {
        if (g_gunHeld != 0) { Queue(RIGHT, 0.06f, h.at, 1); Queue(RIGHT, 0.10f, h.at, 0); }
        Queue(RIGHT, 0.16f, reach, 0); Queue(RIGHT, 0.12f, reach, 0); Queue(RIGHT, 0.12f, reach, 1); Queue(RIGHT, 0.10f, reach, 0);
        g_holdGun = false;
    } else {
        Queue(RIGHT, 0.10f, h.at, 0); Queue(RIGHT, 0.16f, reach, 0); Queue(RIGHT, 0.12f, reach, 0); Queue(RIGHT, 0.14f, reach, 1);
        g_holdGun = true;
    }
    g_reaching = now() + 0.60;
    Log("pick up, gun known=%d reach %.2f, %.2f, %.2f", PickupNear(), reach.x, reach.y, reach.z);
}
static void ThrowGrenade() {
    if (g_titan || (!g_supporting && !g_hand[LEFT].steps.empty())) return;
    LetGo(); Log("grenade");
    Vec3 back = { -0.12f, -0.12f, 0.12f }, direction = AimDirection(g_cfg.throwPitch);
    Queue(LEFT, 0.12f, g_cfg.chest, 0); Queue(LEFT, 0.10f, g_cfg.chest, 1);
    Queue(LEFT, 0.12f, back, 1); Queue(LEFT, 0.14f, back + direction * 0.5f, 1, -1, true);
    Queue(LEFT, 0.05f, back + direction * 0.85f, 0);
}
static void Punch() {
    if (g_titan || (!g_supporting && !g_hand[LEFT].steps.empty())) return;
    LetGo();
    // closed beside the gun the fist would grab it again, and a hand on the gun doesn't punch
    Vec3 fist = { -0.34f, -0.20f, 0.10f }, to = { -0.44f, -0.14f, 0.10f };
    Queue(LEFT, 0.09f, fist, 0); Queue(LEFT, 0.05f, fist, 1); Queue(LEFT, 0.12f, to + AimDirection(0) * 0.55f, 1, -1, true); Queue(LEFT, 0.08f, fist, 0);
}

// ---------- keyboard and mouse ----------
static bool Held(int vk) { return g_down[vk] || now() - g_pressed[vk] < 0.07; }
// right mouse and Ctrl either work while held, or one press switches them on and the next off
static bool g_aimOn = false, g_crouchOn = false;
static bool AimHeld() { return g_cfg.toggleAim ? g_aimOn : Held(VK_RBUTTON); }
static bool CrouchHeld() { return g_cfg.toggleCrouch ? g_crouchOn : Held(VK_CONTROL); }
static bool MenuMode() { return g_menu != g_menuOverride; }
static void Recenter() { g_seatAt = g_titan ? now() + 0.1 : 0; g_centered = false; g_pitch = 0; if (!g_titan && g_gunHeld != 0) g_redraw = now() + 0.4; }

static void SendGameKey(int vk, bool down) {
    if (!g_window) return;
    LPARAM scan = LPARAM(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16 | 1;
    PostMessageW(g_window, down ? WM_KEYDOWN : WM_KEYUP, vk, down ? scan : scan | 0xC0000000);
}
static float g_headYaw = 0; static bool g_useBlocked = false;   // this press of E picks up a gun instead
static void OnPress(int vk) {
    if (vk == VK_F8) {
        g_active = !g_active;
        for (Hand& h : g_hand) { h.steps.clear(); h.grip = h.trigger = false; }
        g_supporting = false;
        Log("mouse and keyboard %s", g_active ? "on" : "off, real controllers in use");
        return;
    }
    if (!g_active) return;
    if (vk == VK_F6 && !MenuMode()) {
        g_tuning = !g_tuning && !g_titan && !g_dead; ShowTune();
        Log("tuning %s for %s", g_tuning ? "on" : "off", g_gunKey.c_str()); return;
    }
    if (g_tuning) {
        if (vk == VK_ESCAPE) { g_tuning = false; ShowTune(); }   // the game's menu opens as well
        if (vk == VK_UP || vk == VK_DOWN) { g_tuneRow = (g_tuneRow + (vk == VK_DOWN ? 1 : TUNE_ROWS - 1)) % TUNE_ROWS; ShowTune(); return; }
        if (g_tuneRow >= 3 && (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_BACK)) {   // switches for all guns
            if (vk == VK_BACK) return;
            if (g_tuneRow == 3) { g_cfg.toggleAim = !g_cfg.toggleAim; g_aimOn = false; SaveSwitch(L"toggle_aim", g_cfg.toggleAim); }
            if (g_tuneRow == 4) { g_cfg.toggleCrouch = !g_cfg.toggleCrouch; g_crouchOn = false; SaveSwitch(L"toggle_crouch", g_cfg.toggleCrouch); }
            if (g_tuneRow == 5) { g_cfg.endless = !g_cfg.endless; SaveSwitch(L"endless_ammo", g_cfg.endless); ShowAmmo(); }
            ShowTune(); Log("toggle_aim=%d toggle_crouch=%d endless_ammo=%d", g_cfg.toggleAim, g_cfg.toggleCrouch, g_cfg.endless);
            return;
        }
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_BACK) {
            float d = vk == VK_RIGHT ? 1.f : -1.f; Tune& t = g_tune;
            if (vk == VK_BACK) t = BuiltInTune();
            else if (g_tuneRow == 0) t.closer += d; else if (g_tuneRow == 1) t.up += d; else t.right += d;
            SaveTune(); ShowTune();
            Log("tune %s: %.0f cm closer, %.0f mm up, %.0f mm right", g_gunKey.c_str(), t.closer, t.up, t.right);
            return;
        }
    }
    if (vk == VK_F5) {
        g_cfg.endless = !g_cfg.endless; SaveSwitch(L"endless_ammo", g_cfg.endless); ShowAmmo();
        if (g_tuning) ShowTune(); else Notice(g_cfg.endless ? "Endless ammo ON" : "Endless ammo OFF");
        Log("endless_ammo=%d", g_cfg.endless); return;
    }
    if (vk == VK_F7) { g_menuOverride = !g_menuOverride; Log("menu pointer override %d", g_menuOverride); return; }
    if (vk == VK_PRIOR || vk == VK_NEXT || vk == VK_HOME || vk == VK_END) {
        float up = vk == VK_PRIOR ? 1.f : vk == VK_NEXT ? -1.f : 0, side = vk == VK_HOME ? 1.f : vk == VK_END ? -1.f : 0;
        if (AimHeld()) { g_cfg.ads.y += up * 0.005f; g_cfg.ads.x -= side * 0.005f; }   // aiming: move the gun itself
        else { g_cfg.gunPitch += up; g_cfg.gunYaw += side; }
        SaveTuning(); return;
    }
    if (MenuMode()) return;
    switch (vk) {
    case 'Z': Recenter(); break;
    case '1': g_redraw = 0; g_aimOn = false; DrawGun(0); break;
    case '2': g_redraw = 0; g_aimOn = false; DrawGun(1); break;
    case '3': g_redraw = 0; g_aimOn = false; DrawGun(3); break;
    case 'X': PickUp(g_headYaw); break;
    case 'E': g_useBlocked = PickupNear(); if (g_useBlocked) PickUp(g_headYaw); break;
    case 'Q': case 'G': ThrowGrenade(); break;   // G is a Titan ability, on foot it throws as well
    case VK_RBUTTON: g_aimOn = !g_aimOn && !g_titan; break;
    case VK_CONTROL: g_crouchOn = !g_crouchOn && !g_titan; break;
    case VK_SPACE: case VK_SHIFT: g_crouchOn = false; break;   // jumping or sprinting stands you up
    case 'F': Punch(); break;
    case 'R':
        if (g_titan) break;
        if (HandReloads() && g_gunHeld && g_sightKind != 3) StartReload();
        else { Log("reload"); SendGameKey(VK_F9, true); SendGameKey(VK_F9, false); }
        break;
    }
}
static void Key(int vk, bool down) {
    if (vk <= 0 || vk > 255) return;
    if (down && !g_down[vk]) { g_pressed[vk] = now(); g_presses.push_back(vk); }
    g_down[vk] = down;
}

static void OnRawInput(HRAWINPUT handle) {
    BYTE buffer[256]; UINT size = sizeof(buffer);
    if (GetRawInputData(handle, RID_INPUT, buffer, &size, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
    const RAWINPUT* raw = reinterpret_cast<RAWINPUT*>(buffer);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_focus || g_sim) return;
    if (raw->header.dwType == RIM_TYPEKEYBOARD) {
        int vk = raw->data.keyboard.VKey;
        Key(vk, !(raw->data.keyboard.Flags & RI_KEY_BREAK));
    } else if (raw->header.dwType == RIM_TYPEMOUSE) {
        const RAWMOUSE& m = raw->data.mouse;
        if (!(m.usFlags & MOUSE_MOVE_ABSOLUTE)) { g_mouseX += m.lLastX; g_mouseY += m.lLastY; }
        USHORT b = m.usButtonFlags;
        if (b & RI_MOUSE_LEFT_BUTTON_DOWN) Key(VK_LBUTTON, true);
        if (b & RI_MOUSE_LEFT_BUTTON_UP) Key(VK_LBUTTON, false);
        if (b & RI_MOUSE_RIGHT_BUTTON_DOWN) Key(VK_RBUTTON, true);
        if (b & RI_MOUSE_RIGHT_BUTTON_UP) Key(VK_RBUTTON, false);
        if (b & RI_MOUSE_MIDDLE_BUTTON_DOWN) Key(VK_MBUTTON, true);
        if (b & RI_MOUSE_MIDDLE_BUTTON_UP) Key(VK_MBUTTON, false);
        if (b & RI_MOUSE_WHEEL) g_presses.push_back(g_gunSlot == 0 ? '2' : '1');
    }
}

// the game must not also react to the keys the layer turns into controller input
static bool PassKey(WPARAM vk) {
    return vk == VK_ESCAPE || vk == VK_OEM_3 || vk == VK_RETURN || (vk >= VK_F1 && vk <= VK_F12 && vk != VK_F5 && vk != VK_F6 && vk != VK_F7 && vk != VK_F8);
}
// the mod posts key messages of its own (Space to skip, Esc), only real key presses may be held back
static bool FromKeyboard() {
    INPUT_MESSAGE_SOURCE source = {};
    return GetCurrentInputMessageSource(&source) && source.originId != IMO_UNAVAILABLE;
}
static LRESULT CALLBACK GameProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    bool swallow = false; WNDPROC old;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        old = g_procs[w];
        if (g_active) {
            if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)
                swallow = !MenuMode() && !PassKey(wp) && !(g_dead && wp == VK_SPACE) && FromKeyboard() && !(msg == WM_SYSKEYDOWN && (wp == VK_F4 || wp == VK_TAB));
            else if (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) swallow = true;
        }
    }
    return swallow ? 0 : CallWindowProcW(old, w, msg, wp, lp);
}

static void ReadGameState(const std::wstring& states, const std::wstring& profile) {
    // what the last session left behind doesn't count
    static uint64_t stamps[5] = { FileStamp(states + L"\\ui.txt"), FileStamp(states + L"\\client.txt") };
    auto changed = [&](int i, const std::wstring& path) { uint64_t s = FileStamp(path); if (!s || s == stamps[i]) return false; stamps[i] = s; return true; };
    if (changed(4, states + L"\\reload.txt")) {   // see StartReload
        int out, lit, clip;
        if (sscanf_s(ReadText(states + L"\\reload.txt").c_str(), "%d %d %d", &out, &lit, &clip) == 3) {
            std::lock_guard<std::mutex> lock(g_mutex); g_magOut = out != 0; g_magLit = lit != 0; g_magClip = clip;
            if (g_reload) Log("reload state: magazine %s, highlight %d, clip %d", out ? "out" : "in", lit, clip);
        } else stamps[4] = 0;
    }
    if (changed(0, states + L"\\ui.txt")) {
        std::string s = ReadText(states + L"\\ui.txt");
        std::lock_guard<std::mutex> lock(g_mutex);
        int menu, startup;
        if (sscanf_s(s.c_str(), "%d %d", &menu, &startup) == 2) {
            if (g_menu != (menu != 0)) g_menuOverride = false;
            g_menu = menu != 0; g_startup = startup; g_haveScripts = true; Log("menu=%d startup=%d", g_menu, g_startup);
        }
        else stamps[0] = 0;   // caught while being written
    }
    if (changed(1, states + L"\\client.txt")) {
        int titan, gun, slot, alive; float forward = 0, right = 0, up = 0, pf = 0, pr = 0, pu = 0, down = 0, turn = 0, roll = 0, lf = 0, lr = 0, lu = 0; int kind = 0, weight = 1, level = 0, bolt = 0, clip = 0, shots = 0; char key[64] = ""; float shotRight = 0, shotUp = 0;
        int n = sscanf_s(ReadText(states + L"\\client.txt").c_str(), "%d %d %d %d %d %d %d %f %f %f %f %f %f %f %f %f %f %f %f %d %d %d %63s %f %f", &titan, &gun, &slot, &alive, &level, &weight, &kind, &forward, &right, &up, &down, &turn, &roll, &lf, &lr, &lu, &pf, &pr, &pu, &bolt, &clip, &shots, key, unsigned(sizeof(key)), &shotRight, &shotUp);
        if (n >= 22 && n <= 25) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (n >= 23 && g_gunKey != key) { g_gunKey = key; LoadTune(); ShowTune(); if (HaveGunKey()) Log("gun %s", key); }
            if (g_tuning && (titan || !alive)) { g_tuning = false; ShowTune(); }
            g_titan = titan != 0; g_gunHeld = gun; g_gunSlot = slot; g_dead = !alive; g_haveScripts = true;
            // thrown about by a fall the gun is measured askew, no gun really leans more than a few degrees. The Archer does, by 34.
            float most = kind == 3 ? 45.f : 20.f;
            if (fabsf(down) < most && fabsf(turn) < most && fabsf(roll) < most) {
            // the script counts inches from the hand bone, which sits this far from the controller
            g_sight = up > 1 ? Vec3{ right * 0.0254f, up * 0.0254f - 0.006f, forward * 0.0254f - 0.005f } : USUAL_SIGHT;
            g_straighten = conj(mul(mul(rotY(rad(turn)), rotX(rad(-down))), rotZ(rad(-roll))));
            // with both hands on it the mod points the gun from the right controller to the left one
            g_fore = lf || lr || lu ? Vec3{ 0, 0, (std::max)(lf * 0.0254f, 0.10f) } : Vec3{};
            } else Log("gun askew, not measured: %.0f, %.0f, %.0f", down, turn, roll);
            g_sightKind = (std::min)((std::max)(kind, 0), 3); g_weight = (std::min)((std::max)(weight, 0), 2);
            static int boltLevel = 0;   // put away with the bolt still open it stays due until the gun is back
            if (level != boltLevel || (!bolt && !gun)) g_boltDue = false; else if (shots > g_shots) g_boltDue = true;   // also after a reload from empty: that can cost a round, but without it the first click is sometimes dead
            if (level != boltLevel || shots != g_shots || !bolt) g_dry = 0;
            g_boltGun = bolt != 0; g_clip = clip; g_shots = shots; boltLevel = level;
            // a level or a saved game starts with the gun on the back
            static int lastLevel = 0; static bool wasDead = false;
            if (level != lastLevel || (wasDead && alive)) g_redraw = now() + 1;
            lastLevel = level; wasDead = !alive;
            bool near_ = pf || pr || pu, was = g_pickup.x || g_pickup.y || g_pickup.z;
            g_pickup = { pr * 0.0254f, pu * 0.0254f, pf * 0.0254f };
            char text[160]; sprintf_s(text, "titan=%d gun=%d slot=%d alive=%d sight %d at %.3f, %.3f, %.3f tilt %.0f, %.0f, %.0f left %.2f, %.2f, %.2f", titan, gun, slot, alive, kind, g_sight.x, g_sight.y, g_sight.z, down, turn, roll, g_fore.x, g_fore.y, g_fore.z);
            static std::string last; if (last != text) { last = text; Log("%s", text); }
            if (near_ != was) Log(near_ ? "gun in reach %.2f, %.2f, %.2f" : "no gun in reach", g_pickup.x, g_pickup.y, g_pickup.z);
        } else stamps[1] = 0;
    }
    if (changed(2, profile)) {
        std::string s = ReadText(profile);
        auto value = [&](const char* name, float fallback) {
            size_t i = s.find(std::string(name) + " \"");
            return i == std::string::npos ? fallback : float(atof(s.c_str() + i + strlen(name) + 2));
        };
        std::lock_guard<std::mutex> lock(g_mutex);
        g_toggleGrip = value("tf2vr_toggle_grip", 0) != 0; g_turnSpeed = (std::max)(30.f, value("tf2vr_turn_speed", 210));
        g_gunTilt = value("tf2vr_gun_angle_offset", -15); g_titanFollows = value("tf2vr_titan_hmd_steering", 1) != 0;
        Log("mod settings: toggle_grip=%d turn_speed=%.0f gun_angle_offset=%.0f", g_toggleGrip, g_turnSpeed, g_gunTilt);
    }
    if (changed(3, g_ini)) { std::lock_guard<std::mutex> lock(g_mutex); LoadConfig(); ShowAmmo(); Log("settings loaded"); }
    static uint64_t guns = 0; uint64_t g = FileStamp(GunsIni());   // also when edited by hand
    if (g != guns) { guns = g; std::lock_guard<std::mutex> lock(g_mutex); LoadTune(); }
}

static void ReadRoll(const std::wstring& path) {   // changes with every picture while you jump
    static uint64_t stamp = FileStamp(path); static bool rolled = false;
    uint64_t s = FileStamp(path); float roll;
    if (!s || s == stamp || sscanf_s(ReadText(path).c_str(), "%f", &roll) != 1) return;
    stamp = s;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_unroll = rotZ(rad(roll));
    if (rolled != (fabsf(roll) > 2.5f)) { rolled = !rolled; Log(rolled ? "gun rolled %.1f" : "gun level %.1f", roll); }
}

static void InputThread() {
    WNDCLASSW c = {}; c.lpfnWndProc = DefWindowProcW; c.hInstance = g_module; c.lpszClassName = L"KbmVrInput";
    RegisterClassW(&c);
    HWND sink = CreateWindowExW(0, c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_module, nullptr);
    wchar_t exe[MAX_PATH], appData[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH); GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH);
    std::wstring game = std::wstring(exe).substr(0, std::wstring(exe).find_last_of(L'\\'));
    std::wstring states = game + L"\\TF2VR\\save_data\\KBM.VR"; { std::lock_guard<std::mutex> lock(g_mutex); g_states = states; g_tuning = false; ShowTune(); ShowAmmo(); }
    std::wstring profile = std::wstring(appData) + L"\\Respawn\\Titanfall2_VR\\profile\\profile.cfg";
    double lastRegister = 0, lastPoll = 0; bool clipped = false;
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_INPUT) OnRawInput(reinterpret_cast<HRAWINPUT>(msg.lParam));
            DispatchMessageW(&msg);
        }
        double t = now();
        if (t - lastRegister > 1) {   // the game can take the mouse back
            RAWINPUTDEVICE devices[2] = { { 1, 2, RIDEV_INPUTSINK, sink }, { 1, 6, RIDEV_INPUTSINK, sink } };
            RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE)); lastRegister = t;
        }
        ReadRoll(states + L"\\roll.txt");
        if (t - lastPoll > 0.03) {
            lastPoll = t;
            ReadGameState(states, profile);
            HWND front = g_sim ? FindWindowW(L"Respawn001", nullptr) : GetForegroundWindow(); DWORD pid = 0; wchar_t name[64] = L"";
            GetWindowThreadProcessId(front, &pid); GetClassNameW(front, name, 64);
            bool ours = pid == GetCurrentProcessId() && wcscmp(name, L"ConsoleWindowClass") != 0;
            if (ours && front != g_window) {
                bool hook;
                {
                    std::lock_guard<std::mutex> lock(g_mutex);
                    g_window = front; hook = !g_procs.count(front);
                    if (hook) g_procs[front] = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(front, GWLP_WNDPROC));
                }
                if (hook) SetWindowLongPtrW(front, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(GameProc));
                Log("game window in front, class=%ls", name);
            }
            bool clip;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                if (g_focus && !ours && !g_sim) memset(g_down, 0, sizeof(g_down));
                g_focus = ours; clip = ours && g_active && !g_sim;
            }
            if (clip) {   // keeps clicks from landing on another window
                RECT r; GetWindowRect(front, &r);
                RECT middle = { (r.left + r.right) / 2, (r.top + r.bottom) / 2, (r.left + r.right) / 2 + 1, (r.top + r.bottom) / 2 + 1 };
                ClipCursor(&middle);
            } else if (clipped) ClipCursor(nullptr);
            clipped = clip;
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 3, QS_ALLINPUT);
    }
}

// ---------- the weight of a gun ----------
// The mod lets guns trail behind the hands, p += (hand - p) * (1 - exp(-dt / seconds)), the heavier the longer. With a sight at the
// eye every movement of the head then shows. So the controller is sent ahead by just as much as the mod will hold it back.
static const float POSITION_SECONDS[3] = { 0.04f, 0.065f, 0.09f }, ROTATION_SECONDS[3] = { 0.06f, 0.09f, 0.13f };
static Pose g_trail; static bool g_trailing = false;   // where the mod has the gun
static Pose PlainHand(const Frame& f, int hand, Pose gameHead) {
    const HandFrame& h = f.hand[hand]; Quat heading = rotY(f.heading);
    Quat aim = mul(rotY(h.yaw), rotX(h.pitch));
    if (h.gun) aim = mul(mul(aim, f.straighten), rotX(rad(-g_gunTilt)));
    return { aim, gameHead.p + rot(heading, { h.offset.x, h.offset.y, -h.offset.z }) };
}
static Quat Turned(Quat q, float times, float most) {   // the same turn, longer or shorter
    if (q.w < 0) q = { -q.x, -q.y, -q.z, -q.w };
    float s = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z); if (s < 1e-6f) return { 0, 0, 0, 1 };
    float half = (std::min)(atan2f(s, q.w) * times, most / 2), k = sinf(half) / s;
    return { q.x * k, q.y * k, q.z * k, cosf(half) };
}
static Pose SendAhead(Pose want, float dt, bool ahead) {
    if (!g_trailing) { g_trail = want; g_trailing = true; return want; }
    float a = 1 - expf(-dt / POSITION_SECONDS[g_weight]), b = 1 - expf(-dt / (ROTATION_SECONDS[g_weight] * (g_supporting ? 0.65f : 1)));
    Pose send = want;
    if (ahead) {
        Vec3 step = (want.p - g_trail.p) * (1 / a); float length = Length(step);
        send.p = g_trail.p + step * (length > 0.6f ? 0.6f / length : 1);
        send.q = mul(g_trail.q, Turned(mul(conj(g_trail.q), want.q), 1 / b, rad(100)));
    }
    g_trail.p = g_trail.p + (send.p - g_trail.p) * a;
    g_trail.q = Normal(mul(g_trail.q, Turned(mul(conj(g_trail.q), send.q), b, PI)));
    return send;
}

// ---------- one step per headset frame ----------
static void Advance(Pose head, XrTime time) {   // g_mutex held, head in real tracking space
    double t = now(); float dt = float((std::min)((std::max)(t - g_lastFrame, 0.001), 0.1)); g_lastFrame = t;
    if (!g_centered) { g_center = yawOf(head.q); g_centered = true; }
    if (!g_frames.empty()) g_headYaw = wrap(yawOf(mul(g_m, head).q) - wrap(g_center + yawOf(g_m.q)));
    while (!g_presses.empty() && !g_bolt && !g_reload) {   // with the bolt open or a magazine out everything else waits
        int vk = g_presses.front(); g_presses.pop_front(); OnPress(vk); }
    // on foot no controller button of the mod uses what you look at, the game's own E key does
    static bool using_ = false; bool use = g_active && (g_focus || g_testing) && !MenuMode() && !g_useBlocked && Held('E');
    if (use != using_) { using_ = use; SendGameKey('E', use); Log("use %s", use ? "held" : "released"); }
    if (Held('Z') && g_redraw) g_redraw = now() + 0.4;
    if (g_redraw && now() > g_redraw && !MenuMode() && !g_titan && !g_dead && g_gunHeld != 0) { g_redraw = 0; DrawGun(g_gunSlot); }
    float dx = float(g_mouseX), dy = float(g_mouseY); g_mouseX = g_mouseY = 0;
    bool menu = MenuMode(); Pose gameHead = mul(g_m, head);
    float turn = g_frames.empty() ? 0 : yawOf(g_m.q), heading = wrap(g_center + turn);
    Snapshot in = {};
    if (g_titan || g_dead) g_aimOn = g_crouchOn = false;
    if (g_noticeUntil && now() > g_noticeUntil) { g_noticeUntil = 0; ShowTune(); }
    bool ads = !menu && !g_titan && (AimHeld() || g_tuning);   // while tuning the gun stays at the eye
    static bool locking = false; bool lock = ads && g_active && g_sightKind == 3 && g_gunHeld != 0 && !g_dead;   // the launcher's own aiming, see KbmVR_LauncherAim
    if (lock != locking) { locking = lock; SendGameKey(VK_F11, lock); }

    // once in the cockpit the mod is made to recenter, then it is known where its axis is
    static bool wasTitan = false; static bool boarded = false;
    if (g_titan != wasTitan) { wasTitan = g_titan; g_seated = false; boarded = g_titan; g_seatAt = g_titan ? t + 2.5 : 0; if (!g_titan) g_redraw = t + 1; }   // outside again the hands are empty
    bool recenter = g_active && g_titan && !menu && boarded && g_seatAt && t > g_seatAt;
    if (g_seatAt && t > g_seatAt + 0.12 && !menu) {
        Vec3 back = rot(rotY(yawOf(gameHead.q)), Vec3{ 0, 0, g_cfg.neck }); g_seat = gameHead.p + back; g_seated = g_titan; boarded = false; g_seatAt = 0; Log("seat at %.2f, %.2f", g_seat.x, g_seat.z);
    }
    if (g_active) {
        float scale = rad(g_cfg.sensitivity) * (menu ? g_cfg.menuScale : ads ? g_cfg.adsScale : 1), up = g_cfg.invertY ? 1.f : -1.f;
        if (menu) {
            if (!g_wasMenu) { g_menuBase = yawOf(gameHead.q); g_menuYaw = g_menuPitch = 0; }
            g_menuYaw = (std::min)((std::max)(g_menuYaw - dx * scale, -1.f), 1.f);
            g_menuPitch = (std::min)((std::max)(g_menuPitch + dy * up * scale, -0.8f), 0.8f);
        } else {
            g_pitch = (std::min)((std::max)(g_pitch + dy * up * scale, rad(-85)), rad(85));
            float yaw = -dx * scale;
            if (g_titan && !(g_cfg.titanDirect && g_titanFollows)) {   // the Titan turns at its own pace, through the turn stick
                g_pendingTurn = (std::min)((std::max)(g_pendingTurn + yaw, rad(-60)), rad(60));
                float step = rad(g_turnSpeed) * dt, use = (std::min)((std::max)(g_pendingTurn, -step), step);
                in.stick[RIGHT].x = -use / step; g_pendingTurn -= use;
            } else {   // rotate the world about the head
                g_pendingTurn = 0;
                Vec3 axis = g_titan && g_seated ? Vec3{ g_seat.x, gameHead.p.y, g_seat.z } : gameHead.p;
                Pose about = { rotY(yaw), axis - rot(rotY(yaw), axis) };
                g_m = Normal(mul(about, g_m)); gameHead = mul(g_m, head);
                heading = wrap(heading + yaw);
            }
        }
        g_wasMenu = menu;
        static Vec3 logged = {}; static double loggedAt = 0;   // how far the head is from where the game's tracking started
        if (Length(gameHead.p - logged) > 0.25f && t - loggedAt > 1) { logged = gameHead.p; loggedAt = t; Log("head at %.2f, %.2f, %.2f for the game, %.2f, %.2f, %.2f really, turned %.0f", gameHead.p.x, gameHead.p.y, gameHead.p.z, head.p.x, head.p.y, head.p.z, deg(heading)); }
        bool jumped = fabsf(dx * scale) > rad(1.5) || fabsf(dy * scale) > rad(1.5);   // within one picture, the left hand loses the gun

        Vec3 restRight = ads ? Vec3{ 0, 0, 0 } : g_cfg.hip;
        if (ads) {   // the line from the eye through the sight follows the mouse
            Vec3 eye = rot(mul(rotY(-heading), gameHead.q), g_eyes[g_cfg.aimEye < 0 ? 0 : 1]);
            // aim tuning turns the gun about its sight, so the sight stays at the eye and the bullets move against it
            Vec3 sight = { g_cfg.ads.x + g_tune.right * 0.001f, g_cfg.ads.y + g_tune.up * 0.001f, g_cfg.ads.z + g_cfg.eyeTo[g_sightKind] - g_tune.closer * 0.01f };
            restRight = Vec3{ eye.x, eye.y, -eye.z } + Turned(sight, g_pitch, 0) - Turned(g_sight, g_pitch, 0);
        }
        Vec3 before[2] = { g_hand[LEFT].at, g_hand[RIGHT].at };
        Vec3 restLeft = g_cfg.left;
        int swipe = -1;
        if (g_titan && !menu) swipe = Held('Q') ? 0 : Held(VK_MBUTTON) ? 1 : Held('G') ? 2 : Held('V') ? 3 : -1;
        if (swipe != g_swipe) {
            g_swipe = swipe; g_hand[LEFT].steps.clear();
            if (swipe >= 0) {
                static const Vec3 ways[4] = { { 0, 1, 0 }, { 0, 0, 1 }, { 0, -1, 0 }, { 0, 0, -1 } };
                Vec3 to = restLeft + ways[swipe] * g_cfg.swipe;
                Queue(LEFT, 0.06f, restLeft, 0, 1); Queue(LEFT, 0.15f, to, 0, 1);
            }
        }
        if (swipe >= 0) { static const Vec3 ways[4] = { { 0, 1, 0 }, { 0, 0, 1 }, { 0, -1, 0 }, { 0, 0, -1 } }; restLeft = restLeft + ways[swipe] * g_cfg.swipe; }
        else if (!menu && Held(VK_TAB)) restLeft = g_cfg.brow;
        MoveHand(RIGHT, restRight, t, dt);
        // the left hand holds the gun too while aiming (two_hands=1) or always (2), when it has nothing else to do
        static double moved = 0;   // when the mod's gun last trailed behind the hand
        if (jumped || (!g_frames.empty() && g_trailing && Length(g_frames.back().gun.p - g_trail.p) > 0.01f)) moved = t;
        bool support = (g_cfg.twoHands >= 2 || (g_cfg.twoHands == 1 && ads)) && !g_reload && !menu && !g_titan && g_gunHeld && g_hand[RIGHT].steps.empty() && (g_fore.x || g_fore.y || g_fore.z) && !Held(VK_TAB);
        if (support) {
            float c = cosf(g_pitch), s = sinf(g_pitch);
            Vec3 fore = g_fore + g_cfg.fore; (void)c; (void)s;
            restLeft = g_hand[RIGHT].at + Turned(fore, g_pitch, 0);
        }
        // the mod loses the left hand's hold when the gun jumps to the eye and back, and a closed hand then takes a magazine:
        // let go for that move and grab again once the gun is there
        static bool wasAds = false;
        if (!support || ads != wasAds || jumped) LetGo();
        wasAds = ads;
        // pulled the trigger and nothing happened: the chamber is empty then too
        if (g_boltGun && !g_boltDue && g_clip > 0 && !menu && !g_bolt && Held(VK_LBUTTON) && !g_dry) g_dry = t;
        if (g_dry && t - g_dry > 0.45) { g_dry = 0; if (!g_bolt) g_boltDue = true; }
        if (g_boltDue && g_boltGun && g_clip > 0 && !menu) { WorkBolt(); if (g_bolt) g_boltDue = false; }
        if (g_bolt) {
            static Vec3 from = {}; static double began = 0; if (began != g_bolt) { began = g_bolt; from = g_hand[LEFT].at; }
            Vec3 on; bool closed; float since = float(t - g_bolt) / g_cfg.boltSlow, c = cosf(g_pitch), s = sinf(g_pitch);
            bool going = BoltHand(since, on, closed) && g_gunHeld && !menu && g_hand[RIGHT].steps.empty();
            Vec3 to = g_hand[RIGHT].at + Vec3{ on.x, on.y * c + on.z * s, on.z * c - on.y * s };
            Hand& h = g_hand[LEFT]; h.steps.clear(); h.at = since < BOLT_REACH ? from + (to - from) * (since / BOLT_REACH) : to; h.grip = going && closed;
            if (!going) { if (closed || since < BOLT_REACH) g_boltDue = true; g_bolt = 0; }   // interrupted: once more
        } else if (g_reload) {
            Hand& h = g_hand[LEFT]; h.steps.clear(); h.grip = false;
            float s = float(t - g_stepSince) / g_cfg.reloadSlow;
            auto ease = [](float k) { k = (std::min)((std::max)(k, 0.f), 1.f); return k * k * (3 - 2 * k); };
            auto toward = [&](Vec3 to, float length) { h.at = g_stepFrom + (to - g_stepFrom) * ease(s / length); };
            auto onGun = [&](Vec3 v) { return g_hand[RIGHT].at + Turned(v, g_pitch, 0); };
            auto alongGun = [&](Vec3 p) { p = p - g_hand[RIGHT].at; float c = cosf(g_pitch), n = sinf(g_pitch); return Vec3{ p.x, p.y * c - p.z * n, p.z * c + p.y * n }; };
            auto next = [&](int step) { g_reloadStep = step; g_stepSince = t; g_stepFrom = h.at; s = 0; };
            if (g_magOut && g_magLit) g_sawLit = true;
            bool in = g_sawLit && !g_magOut;   // the mod has taken the magazine
            g_ejecting = g_reloadStep == R_EJECT;
            g_reloadTurn = g_reloadStep >= R_SCAN && g_reloadStep <= R_LET_GO ? 1.f : 0.f;
            if (in && (g_reloadStep == R_TO_GUN || g_reloadStep == R_SCAN)) { Log("magazine in on the way"); next(R_LET_GO); }
            // the highlight goes out where the magazine lines up with the well: push up from there, wherever that was
            else if ((g_reloadStep == R_TO_GUN || g_reloadStep == R_SCAN) && g_sawLit && g_magOut && !g_magLit) {
                g_well = alongGun(h.at); Log("magazine well found %.3f up, %.3f along the gun", g_well.y, g_well.z); next(R_PUSH);
            }
            switch (g_reloadStep) {
            case R_EJECT: if (s > 0.15f) next(R_TO_POUCH); break;
            case R_TO_POUCH: toward(g_cfg.magPouch, 0.30f); if (s > 0.30f) next(R_TAKE); break;
            case R_TAKE:
                h.at = g_cfg.magPouch; h.grip = s > 0.07f;
                if (s > 0.18f && !g_magOut) { Log("the magazine did not drop"); next(R_BACK); }   // the companion's reload then
                else if (s > 0.18f) next(R_TO_GUN);
                break;
            case R_TO_GUN: { h.grip = true; bool end; toward(onGun(ScanPoint(0, end)), 0.35f); if (s > 0.35f) next(R_SCAN); break; }
            case R_SCAN: {   // along under the gun until the highlight goes out
                h.grip = true; bool end; h.at = onGun(ScanPoint(SCAN_SPEED * s, end));
                if (end) { g_well = { 0, g_cfg.magWell.y - 0.06f, g_cfg.magWell.z }; Log("magazine well not found, trying %.3f", g_well.z); next(R_PUSH); }
                break;
            }
            case R_PUSH:   // up into it until the mod says it is in
                h.grip = true; g_pushed = (std::min)(PUSH_MOST, PUSH_SPEED * s); h.at = onGun(g_well + Vec3{ 0, g_pushed, 0 });
                if (in || s > PUSH_MOST / PUSH_SPEED + 0.3f) next(R_LET_GO);
                break;
            case R_LET_GO: if (s > 0.15f) next(R_BACK); break;
            case R_BACK: toward(restLeft, 0.25f); break;
            }
            bool done = g_reloadStep == R_BACK && s > 0.25f, stop = !g_gunHeld || menu || g_titan || g_dead || t - g_reload > 8;
            if (done || stop) {   // the companion checks the gun: a magazine still out gets a fresh gun, without endless ammo an empty one is filled
                g_reload = 0; g_ejecting = false; g_reloadTurn = 0; h.grip = false; h.from = h.at;
                SendGameKey(VK_F9, true); SendGameKey(VK_F9, false); Log("hand reload done, magazine %s", g_magOut ? "still out" : "in");
            }
        } else MoveHand(LEFT, restLeft, t, dt);
        if (support && !g_bolt && !g_supporting && g_hand[LEFT].steps.empty() && t - moved > 0.45 && Length(restRight - g_hand[RIGHT].at) < 0.004f && Length(restLeft - g_hand[LEFT].at) < 0.015f) {
            g_supporting = true; g_supportSince = t; Queue(LEFT, 0.12f, restLeft, 1);
            if (g_toggleGrip) Queue(LEFT, 0.05f, restLeft, 0);
            Log("left hand on the gun");
        }
        if (g_supporting && t - g_supportSince < 0.2) g_hand[LEFT].from = restLeft;
        if (g_supporting) g_hand[LEFT].at = restLeft;   // without lag, the mod may aim along both hands
        else if (support && !g_bolt && g_hand[LEFT].steps.empty() && Length(restLeft - g_hand[LEFT].at) < 0.03f) g_hand[LEFT].at = restLeft;   // open, waiting to grip: stays on the gun too

        Frame f = {}; f.time = time; f.m = g_m; f.heading = heading; f.straighten = mul(g_unroll, g_straighten);
        for (int i = 0; i < 2; i++) {
            f.hand[i].offset = g_hand[i].at; f.hand[i].velocity = (g_hand[i].at - before[i]) * (1 / dt);
            f.hand[i].pitch = g_pitch; f.hand[i].yaw = heading;
        }
        f.hand[LEFT].pitch -= rad(g_cfg.reloadTilt) * g_reloadTurn;   // the magazine leans forward into some guns
        if (menu) {
            f.hand[RIGHT] = { { 0.08f, -0.10f, 0.15f }, {}, g_menuPitch, wrap(g_menuBase + g_menuYaw) };
            f.heading = g_menuBase;
        } else {   // the mod tilts guns against the controller to suit a real hand
            f.hand[RIGHT].gun = true; f.hand[RIGHT].pitch += rad(g_cfg.gunPitch); f.hand[RIGHT].yaw = wrap(heading + rad(g_cfg.gunYaw));
            if (now() < g_reaching) { f.hand[RIGHT].gun = false; f.hand[RIGHT].pitch = g_reachPitch; f.hand[RIGHT].yaw = wrap(heading + g_reachYaw); }
        }
        bool measure = g_startup == 2;
        if (measure) {   // arms straight out, both triggers held
            float facing = yawOf(gameHead.q);
            for (int i = 0; i < 2; i++) f.hand[i] = { { i == RIGHT ? g_cfg.armSpan / 2 : -g_cfg.armSpan / 2, -0.20f, 0 }, {}, 0, facing };
            f.heading = facing;
        }
        // only with the gun at rest in the hands: holsters and pickups need the hand itself
        bool ahead = g_cfg.steady > 0 && !menu && !g_titan && g_gunHeld && f.hand[RIGHT].gun && g_hand[RIGHT].steps.empty();
        f.gun = SendAhead(PlainHand(f, RIGHT, gameHead), g_testing ? 0.011f : dt, ahead); f.led = ahead;
        g_frames.push_back(f);

        // buttons
        auto& L = in.value[LEFT]; auto& R = in.value[RIGHT];
        R[TRIGGER_TOUCH] = R[PRIMARY_TOUCH] = L[PRIMARY_TOUCH] = 1;
        if (g_focus || g_testing) {
            R[TRIGGER] = Held(VK_LBUTTON);
            if (!menu) {
                Vec2 move = { float(Held('D')) - float(Held('A')), float(Held('W')) - float(Held('S')) };
                float length = sqrtf(move.x * move.x + move.y * move.y);
                if (length > 1) { move.x /= length; move.y /= length; }
                if (g_cfg.moveFollowsAim) {   // the mod walks where you look, W should go where you aim
                    float a = wrap(heading - yawOf(gameHead.q)), c = cosf(a), s = sinf(a);
                    move = { move.x * c - move.y * s, move.x * s + move.y * c };
                }
                in.stick[LEFT] = move;
                L[STICK_CLICK] = now() - g_pressed[VK_SHIFT] < 0.10;
                // the mod keeps a Titan's gun up to the eye, and then the game allows no running. The companion's weapon files
                // make the full stick a run instead: part of it is a walk, Shift gives all of it until the keys are let go
                static bool run = false;
                if (!g_titan || length == 0) run = false; else if (Held(VK_SHIFT)) run = true;
                if (g_titan && !run) in.stick[LEFT] = { move.x * g_cfg.titanWalk, move.y * g_cfg.titanWalk };
                if (CrouchHeld()) in.stick[RIGHT].y = -1;
                R[PRIMARY] = Held(VK_SPACE); L[PRIMARY] = (Held('E') && !g_useBlocked) || (Held(VK_DOWN) && !g_tuning) || (g_dead && Held(VK_SPACE)); L[SECONDARY] = Held(VK_UP) && !g_tuning;
                R[SECONDARY] = (g_titan && Held('R')) || g_ejecting;   // on foot it drops the magazine, see StartReload
                L[TRIGGER] = g_hand[LEFT].trigger || (!g_titan && Held(VK_MBUTTON));
                if (swipe < 0) g_hand[LEFT].trigger = false;
            } else L[SECONDARY] = Held(VK_BACK);
        }
        if (measure) L[TRIGGER] = R[TRIGGER] = L[TRIGGER_TOUCH] = 1;
        L[SQUEEZE] = g_hand[LEFT].grip; R[SQUEEZE] = g_hand[RIGHT].steps.empty() && !g_toggleGrip ? g_holdGun : g_hand[RIGHT].grip;
        if (measure) L[SQUEEZE] = R[SQUEEZE] = 1;
        if (recenter || (!menu && Held('Z'))) L[STICK_CLICK] = R[STICK_CLICK] = 1;
    } else {
        Frame f = {}; f.time = time; f.m = g_m; f.heading = heading; g_frames.push_back(f);
    }
    while (g_frames.size() > 32) g_frames.pop_front();
    for (int i = 0; i < 2; i++) for (int p = 0; p < PART_COUNT; p++) if (g_force[i][p]) in.value[i][p] = 1;
    g_input = in;
}
static const Frame& FrameAt(XrTime time) {   // g_mutex held
    static const Frame none = { 0, IDENTITY };
    if (g_frames.empty()) return none;
    const Frame* best = &g_frames.front();
    for (const Frame& f : g_frames) if (f.time <= time + 500000) best = &f;
    return *best;
}

// ---------- OpenXR ----------
static PFN_GetProc g_next;
static XrInstance g_instance; static XrSession g_session;
static XrSpace g_local, g_view;
static XrPath g_handPath[2], g_touchProfile;
#define NEXT(name) static decltype(&name) name##_next
#define XRFN static XrResult XRAPI
XRFN xrCreateSession(XrInstance, const void*, XrSession*); NEXT(xrCreateSession);
XRFN xrDestroySession(XrSession); NEXT(xrDestroySession);
XRFN xrCreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo*, XrSpace*); NEXT(xrCreateReferenceSpace);
XRFN xrCreateActionSpace(XrSession, const XrActionSpaceCreateInfo*, XrSpace*); NEXT(xrCreateActionSpace);
XRFN xrDestroySpace(XrSpace); NEXT(xrDestroySpace);
XRFN xrLocateSpace(XrSpace, XrSpace, XrTime, XrSpaceLocation*); NEXT(xrLocateSpace);
XRFN xrLocateViews(XrSession, const XrViewLocateInfo*, XrViewState*, uint32_t, uint32_t*, XrView*); NEXT(xrLocateViews);
XRFN xrWaitFrame(XrSession, const void*, XrFrameState*); NEXT(xrWaitFrame);
XRFN xrEndFrame(XrSession, const XrFrameEndInfo*); NEXT(xrEndFrame);
XRFN xrSyncActions(XrSession, const void*); NEXT(xrSyncActions);
XRFN xrSuggestInteractionProfileBindings(XrInstance, const XrSuggestedBindings*); NEXT(xrSuggestInteractionProfileBindings);
XRFN xrGetCurrentInteractionProfile(XrSession, XrPath, XrProfileState*); NEXT(xrGetCurrentInteractionProfile);
XRFN xrGetActionStateBoolean(XrSession, const XrActionStateGetInfo*, XrStateBool*); NEXT(xrGetActionStateBoolean);
XRFN xrGetActionStateFloat(XrSession, const XrActionStateGetInfo*, XrStateFloat*); NEXT(xrGetActionStateFloat);
XRFN xrGetActionStateVector2f(XrSession, const XrActionStateGetInfo*, XrStateVec2*); NEXT(xrGetActionStateVector2f);
XRFN xrGetActionStatePose(XrSession, const XrActionStateGetInfo*, XrStatePose*); NEXT(xrGetActionStatePose);
XRFN xrPollEvent(XrInstance, XrEventBuffer*); NEXT(xrPollEvent);
XRFN xrLocateHandJointsEXT(XrHandTracker, const void*, XrHandJointLocations*); NEXT(xrLocateHandJointsEXT);
static XrResult (XRAPI* xrPathToString_next)(XrInstance, XrPath, uint32_t, uint32_t*, char*);
static XrResult (XRAPI* xrStringToPath_next)(XrInstance, const char*, XrPath*);

struct SpaceInfo { int kind; int hand; Part part; Pose offset; XrAction action; };   // kind: 0 fixed, 1 head, 2 hand
static std::map<XrSpace, SpaceInfo> g_spaces;
static std::map<std::pair<XrAction, int>, std::vector<Part>> g_bindings;
static bool g_profileEvent = false;
static bool g_measured = false;

static bool LocateReal(XrSpace space, XrSpace base, XrTime time, Pose& out, XrFlags64* flags = nullptr) {
    XrSpaceLocation l = { T_SPACE_LOCATION, nullptr, 0, IDENTITY };
    if (xrLocateSpace_next(space, base, time, &l) != XR_SUCCESS || (l.flags & 3) != 3) { if (flags) *flags = l.flags; return false; }
    if (flags) *flags = l.flags;
    out = l.pose; return true;
}
static Pose HandPose(const Frame& f, int hand, Part part, Pose gameHead) {
    Pose p = PlainHand(f, hand, gameHead);
    if (f.led) p = hand == RIGHT ? f.gun : mul(f.gun, mul(inv(PlainHand(f, RIGHT, gameHead)), p));
    Quat aim = p.q;
    if (part == AIM_POSE) return p;
    return { mul(aim, rotX(rad(g_cfg.gripAngle))), p.p };
}
// where a space is in the world the game sees, in our own fixed frame
static bool GamePose(XrSpace space, XrTime time, Pose& out) {   // g_mutex held
    auto i = g_spaces.find(space);
    if (i == g_spaces.end()) return false;
    const Frame& f = FrameAt(time);
    if (i->second.kind == 0) return LocateReal(space, g_local, time, out);
    Pose head;
    if (i->second.kind == 1) { if (!LocateReal(space, g_local, time, head)) return false; out = mul(f.m, head); return true; }
    if (!g_active) { if (!LocateReal(space, g_local, time, head)) return false; out = mul(f.m, head); return true; }
    if (!LocateReal(g_view, g_local, time, head)) return false;
    out = mul(HandPose(f, i->second.hand, i->second.part, mul(f.m, head)), i->second.offset);
    return true;
}

static Part ParsePart(const std::string& s) {
    static const std::pair<const char*, Part> names[] = {
        { "trigger/value", TRIGGER }, { "squeeze/value", SQUEEZE }, { "thumbstick/click", STICK_CLICK }, { "thumbstick/touch", STICK_TOUCH },
        { "x/click", PRIMARY }, { "a/click", PRIMARY }, { "y/click", SECONDARY }, { "b/click", SECONDARY }, { "menu/click", MENU },
        { "trigger/touch", TRIGGER_TOUCH }, { "x/touch", PRIMARY_TOUCH }, { "a/touch", PRIMARY_TOUCH }, { "y/touch", SECONDARY_TOUCH }, { "b/touch", SECONDARY_TOUCH },
        { "grip/pose", GRIP_POSE }, { "aim/pose", AIM_POSE }, { "thumbstick", STICK } };
    for (auto& n : names) if (s == n.first) return n.second;
    return UNKNOWN;
}
static std::string PathText(XrPath path) {
    char text[256] = ""; uint32_t n = 0;
    xrPathToString_next(g_instance, path, 256, &n, text);
    return text;
}

XRFN xrCreateSession(XrInstance instance, const void* info, XrSession* session) {
    XrResult r = xrCreateSession_next(instance, info, session);
    if (r < 0) return r;
    XrReferenceSpaceCreateInfo space = { T_REFERENCE_SPACE_CREATE_INFO, nullptr, REF_LOCAL, IDENTITY };
    XrResult a = xrCreateReferenceSpace_next(*session, &space, &g_local);
    space.refType = REF_VIEW;
    XrResult b = xrCreateReferenceSpace_next(*session, &space, &g_view);
    g_session = *session;
    Log("session created, spaces %d %d", a, b);
    return r;
}
XRFN xrDestroySession(XrSession session) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (session == g_session) { g_spaces.clear(); g_frames.clear(); g_session = 0; }
    return xrDestroySession_next(session);
}
XRFN xrCreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* info, XrSpace* space) {
    XrResult r = xrCreateReferenceSpace_next(session, info, space);
    if (r >= 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_spaces[*space] = { info->refType == REF_VIEW ? 1 : 0, 0, UNKNOWN, info->pose, 0 };
        Log("reference space type %d", info->refType);
    }
    return r;
}
XRFN xrCreateActionSpace(XrSession session, const XrActionSpaceCreateInfo* info, XrSpace* space) {
    XrResult r = xrCreateActionSpace_next(session, info, space);
    if (r >= 0) {
        std::lock_guard<std::mutex> lock(g_mutex);
        int hand = info->sub == g_handPath[RIGHT] || (!info->sub && !g_bindings.count({ info->action, LEFT })) ? RIGHT : LEFT; Part part = GRIP_POSE;
        auto b = g_bindings.find({ info->action, hand });
        if (b != g_bindings.end()) for (Part p : b->second) if (p == GRIP_POSE || p == AIM_POSE) part = p;
        g_spaces[*space] = { 2, hand, part, info->pose, info->action };
        Log("hand space %s %s bound=%d", hand ? "right" : "left", part == AIM_POSE ? "aim" : "grip", b != g_bindings.end());
    }
    return r;
}
XRFN xrDestroySpace(XrSpace space) {
    { std::lock_guard<std::mutex> lock(g_mutex); g_spaces.erase(space); }
    return xrDestroySpace_next(space);
}

// learns the real angle between a Touch controller's grip and its pointing direction, when one is awake
static void MeasureGrip(XrTime time) {   // g_mutex held
    if (g_measured) return;
    XrSpace grip = 0, aim = 0;
    for (auto& s : g_spaces) if (s.second.kind == 2 && s.second.hand == RIGHT) (s.second.part == AIM_POSE ? aim : grip) = s.first;
    Pose p; XrFlags64 flags = 0;
    if (!grip || !aim || !LocateReal(grip, aim, time, p, &flags) || (flags & LOC_ALL) != LOC_ALL) return;
    g_measured = true;
    float tilt = deg(2 * atan2f(p.q.x, p.q.w));
    if (fabsf(tilt - g_cfg.gripAngle) > 0.5f) {
        g_cfg.gripAngle = tilt;
        wchar_t text[32]; swprintf_s(text, L"%.1f", tilt); WritePrivateProfileStringW(L"kbm", L"grip_angle", text, g_ini.c_str());
    }
    Log("real grip to aim: tilt %.1f deg, q=(%.3f %.3f %.3f %.3f) p=(%.3f %.3f %.3f)", tilt, p.q.x, p.q.y, p.q.z, p.q.w, p.p.x, p.p.y, p.p.z);
}

XRFN xrLocateSpace(XrSpace space, XrSpace base, XrTime time, XrSpaceLocation* out) {
    XrResult r = xrLocateSpace_next(space, base, time, out);
    if (r < 0) return r;
    std::lock_guard<std::mutex> lock(g_mutex);
    auto s = g_spaces.find(space), b = g_spaces.find(base);
    if (s == g_spaces.end() || b == g_spaces.end() || (s->second.kind == 0 && b->second.kind == 0)) return r;
    Pose a, c;
    bool virtualHand = g_active && (s->second.kind == 2 || b->second.kind == 2);
    if (!GamePose(space, time, a) || !GamePose(base, time, c)) { if (virtualHand) out->flags = 0; return r; }
    out->pose = Normal(mul(inv(c), a));
    if (virtualHand) out->flags = LOC_ALL;
    for (XrBase* n = static_cast<XrBase*>(out->next); n; n = static_cast<XrBase*>(n->next)) {
        if (n->type != T_SPACE_VELOCITY) continue;
        XrSpaceVelocity* v = reinterpret_cast<XrSpaceVelocity*>(n); const Frame& f = FrameAt(time);
        if (g_active && s->second.kind == 2) {
            Vec3 o = f.hand[s->second.hand].velocity;
            v->linear = rot(conj(c.q), rot(rotY(f.heading), { o.x, o.y, -o.z })); v->angular = { 0, 0, 0 }; v->flags = 3;
        } else if (b->second.kind == 0) {
            Pose real; if (!LocateReal(base, g_local, time, real)) continue;
            Quat q = mul(mul(conj(real.q), f.m.q), real.q);
            v->linear = rot(q, v->linear); v->angular = rot(q, v->angular);
        }
    }
    return r;
}
XRFN xrLocateViews(XrSession session, const XrViewLocateInfo* info, XrViewState* state, uint32_t capacity, uint32_t* count, XrView* views) {
    XrResult r = xrLocateViews_next(session, info, state, capacity, count, views);
    static int calls = 0;
    if (r >= 0 && g_view && capacity >= 2 && calls++ % 200 == 0) {   // where the eyes are in the head, it depends on the lens distance setting
        XrViewLocateInfo own = *info; own.next = nullptr; own.space = g_view; XrViewState flags = { T_VIEW_STATE }; uint32_t n = 0;
        XrView v[2] = {}; v[0].type = v[1].type = views[0].type;
        if (xrLocateViews_next(session, &own, &flags, 2, &n, v) >= 0 && n == 2 && (flags.flags & LOC_ALL) == LOC_ALL && v[1].pose.p.x - v[0].pose.p.x > 0.04f && v[1].pose.p.x - v[0].pose.p.x < 0.09f) {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (calls == 1 || Length(v[1].pose.p - g_eyes[1]) > 0.0005f)
                for (int i = 0; i < 2; i++) Log("eye %d at %.4f, %.4f, %.4f turned %.2f deg, sees %.2f %.2f %.2f %.2f", i, v[i].pose.p.x, v[i].pose.p.y, v[i].pose.p.z, deg(yawOf(v[i].pose.q)), v[i].fov.l, v[i].fov.r, v[i].fov.u, v[i].fov.d);
            g_eyes[0] = v[0].pose.p; g_eyes[1] = v[1].pose.p;
        }
    }
    if (r < 0 || !capacity || (state->flags & 3) != 3) return r;
    std::lock_guard<std::mutex> lock(g_mutex);
    auto b = g_spaces.find(info->space);
    if (b == g_spaces.end() || b->second.kind == 1) return r;
    Pose real, game;
    if (!LocateReal(info->space, g_local, info->displayTime, real) || !GamePose(info->space, info->displayTime, game)) return r;
    Pose change = mul(inv(game), mul(FrameAt(info->displayTime).m, real));
    for (uint32_t i = 0; i < *count && i < capacity; i++) views[i].pose = Normal(mul(change, views[i].pose));
    return r;
}
XRFN xrWaitFrame(XrSession session, const void* info, XrFrameState* state) {
    XrResult r = xrWaitFrame_next(session, info, state);
    if (r < 0) return r;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_lastDisplay = state->displayTime;
    MeasureGrip(state->displayTime);
    Pose head;
    if (LocateReal(g_view, g_local, state->displayTime, head)) Advance(head, state->displayTime);
    return r;
}
// the runtime needs the pictures where your real head is, so undo the turn
XRFN xrEndFrame(XrSession session, const XrFrameEndInfo* info) {
    std::vector<const XrLayerHeader*> layers; std::deque<std::vector<XrProjectionView>> views;
    std::deque<XrLayerProjection> projections; std::deque<XrLayerQuad> quads; std::deque<XrLayerCylinder> cylinders;
    XrFrameEndInfo copy = *info;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        Pose back = inv(FrameAt(info->displayTime).m);
        for (uint32_t i = 0; i < info->layerCount; i++) {
            const XrLayerHeader* layer = info->layers[i]; layers.push_back(layer);
            if (!layer) continue;
            auto s = g_spaces.find(layer->space); Pose game;
            if (s == g_spaces.end() || s->second.kind == 1 || !GamePose(layer->space, info->displayTime, game)) continue;
            Pose change = mul(back, game);   // from the layer's space to our fixed real frame
            if (layer->type == T_LAYER_PROJECTION) {
                projections.push_back(*reinterpret_cast<const XrLayerProjection*>(layer)); XrLayerProjection& p = projections.back();
                views.emplace_back(p.views, p.views + p.viewCount);
                for (XrProjectionView& v : views.back()) v.pose = Normal(mul(change, v.pose));
                p.views = views.back().data(); p.space = g_local; layers.back() = reinterpret_cast<XrLayerHeader*>(&p);
            } else if (layer->type == T_LAYER_QUAD) {
                quads.push_back(*reinterpret_cast<const XrLayerQuad*>(layer)); XrLayerQuad& q = quads.back();
                q.pose = Normal(mul(change, q.pose)); q.space = g_local; layers.back() = reinterpret_cast<XrLayerHeader*>(&q);
            } else if (layer->type == T_LAYER_CYLINDER) {
                cylinders.push_back(*reinterpret_cast<const XrLayerCylinder*>(layer)); XrLayerCylinder& q = cylinders.back();
                q.pose = Normal(mul(change, q.pose)); q.space = g_local; layers.back() = reinterpret_cast<XrLayerHeader*>(&q);
            }
        }
    }
    copy.layers = layers.data();
    return xrEndFrame_next(session, &copy);
}

XRFN xrSyncActions(XrSession session, const void* info) {
    XrResult r = xrSyncActions_next(session, info);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_previous = g_synced; g_synced = g_input;
    if (memcmp(&g_previous, &g_synced, sizeof(Snapshot)) != 0) g_changeTime = g_lastDisplay;
    return r;
}
XRFN xrSuggestInteractionProfileBindings(XrInstance instance, const XrSuggestedBindings* info) {
    if (info->profile == g_touchProfile) {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (uint32_t i = 0; i < info->count; i++) {
            std::string path = PathText(info->bindings[i].binding);
            int hand = path.rfind("/user/hand/right", 0) == 0 ? RIGHT : LEFT;
            size_t at = path.find("/input/");
            if (at == std::string::npos) continue;
            Part part = ParsePart(path.substr(at + 7));
            if (part == UNKNOWN) Log("unused binding %s", path.c_str());
            else g_bindings[{ info->bindings[i].action, hand }].push_back(part);
        }
        Log("touch controller bindings: %zu", g_bindings.size());
    }
    return xrSuggestInteractionProfileBindings_next(instance, info);
}
XRFN xrGetCurrentInteractionProfile(XrSession session, XrPath top, XrProfileState* state) {
    XrResult r = xrGetCurrentInteractionProfile_next(session, top, state);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (r >= 0 && g_active && (top == g_handPath[LEFT] || top == g_handPath[RIGHT])) state->profile = g_touchProfile;
    return r;
}

static float PartValue(const Snapshot& s, int hand, Part part) {
    return part == STICK ? 0 : part < PART_COUNT ? s.value[hand][part] : 0;
}
// the strongest of the action's bindings, for one hand or both
static bool ActionValue(const XrActionStateGetInfo* info, float& current, float& previous, Vec2& stick, Vec2& stickPrevious) {   // g_mutex held
    if (!g_active) return false;
    bool found = false; current = previous = 0; stick = stickPrevious = { 0, 0 };
    for (int hand = 0; hand < 2; hand++) {
        if (info->sub && info->sub != g_handPath[hand]) continue;
        auto b = g_bindings.find({ info->action, hand });
        if (b == g_bindings.end()) continue;
        for (Part p : b->second) {
            found = true;
            current = (std::max)(current, PartValue(g_synced, hand, p)); previous = (std::max)(previous, PartValue(g_previous, hand, p));
            if (p == STICK) { stick = g_synced.stick[hand]; stickPrevious = g_previous.stick[hand]; }
        }
    }
    return found;
}
XRFN xrGetActionStateBoolean(XrSession session, const XrActionStateGetInfo* info, XrStateBool* state) {
    XrResult r = xrGetActionStateBoolean_next(session, info, state);
    std::lock_guard<std::mutex> lock(g_mutex); float c, p; Vec2 a, b;
    if (r >= 0 && ActionValue(info, c, p, a, b)) { state->current = c > 0.5f; state->changed = (c > 0.5f) != (p > 0.5f); state->changeTime = g_changeTime; state->active = 1; }
    return r;
}
XRFN xrGetActionStateFloat(XrSession session, const XrActionStateGetInfo* info, XrStateFloat* state) {
    XrResult r = xrGetActionStateFloat_next(session, info, state);
    std::lock_guard<std::mutex> lock(g_mutex); float c, p; Vec2 a, b;
    if (r >= 0 && ActionValue(info, c, p, a, b)) { state->current = c; state->changed = c != p; state->changeTime = g_changeTime; state->active = 1; }
    return r;
}
XRFN xrGetActionStateVector2f(XrSession session, const XrActionStateGetInfo* info, XrStateVec2* state) {
    XrResult r = xrGetActionStateVector2f_next(session, info, state);
    std::lock_guard<std::mutex> lock(g_mutex); float c, p; Vec2 a, b;
    if (r >= 0 && ActionValue(info, c, p, a, b)) { state->current = a; state->changed = a.x != b.x || a.y != b.y; state->changeTime = g_changeTime; state->active = 1; }
    return r;
}
XRFN xrGetActionStatePose(XrSession session, const XrActionStateGetInfo* info, XrStatePose* state) {
    XrResult r = xrGetActionStatePose_next(session, info, state);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (r >= 0 && g_active) state->active = 1;
    return r;
}
// the runtime won't announce controllers that aren't there
XRFN xrPollEvent(XrInstance instance, XrEventBuffer* event) {
    XrResult r = xrPollEvent_next(instance, event);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (r == 0) Log("headset event %d", int(event->type));   // 40 recentred, 18 session state, 52 controllers changed
    if (r == XR_EVENT_UNAVAILABLE && !g_profileEvent && g_session && !g_frames.empty()) {
        g_profileEvent = true;
        XrEventProfileChanged* e = reinterpret_cast<XrEventProfileChanged*>(event);
        e->type = T_EVENT_PROFILE_CHANGED; e->next = nullptr; e->session = g_session;
        return XR_SUCCESS;
    }
    return r;
}
XRFN xrLocateHandJointsEXT(XrHandTracker tracker, const void* info, XrHandJointLocations* out) {
    XrResult r = xrLocateHandJointsEXT_next(tracker, info, out);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_active) out->active = 0;   // bare hands on the mouse must not replace the virtual ones
    return r;
}

XRFN GetProc(XrInstance instance, const char* name, PFN_void* function) {
    XrResult r = g_next(instance, name, function);
    if (r < 0 || !*function) return r;
#define HOOK(fn) if (!strcmp(name, #fn)) { fn##_next = reinterpret_cast<decltype(&fn)>(*function); *function = reinterpret_cast<PFN_void>(&fn); return r; }
    HOOK(xrCreateSession) HOOK(xrDestroySession) HOOK(xrCreateReferenceSpace) HOOK(xrCreateActionSpace) HOOK(xrDestroySpace)
    HOOK(xrLocateSpace) HOOK(xrLocateViews) HOOK(xrWaitFrame) HOOK(xrEndFrame) HOOK(xrSyncActions)
    HOOK(xrSuggestInteractionProfileBindings) HOOK(xrGetCurrentInteractionProfile) HOOK(xrGetActionStateBoolean)
    HOOK(xrGetActionStateFloat) HOOK(xrGetActionStateVector2f) HOOK(xrGetActionStatePose) HOOK(xrPollEvent) HOOK(xrLocateHandJointsEXT)
    return r;
}
XRFN CreateInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* layer, XrInstance* instance) {
    XrApiLayerCreateInfo copy = *layer; copy.nextInfo = layer->nextInfo->next;
    g_next = layer->nextInfo->nextGetProc;
    XrResult r = layer->nextInfo->nextCreate(info, &copy, instance);
    Log("instance for %s, result %d", info->app.app, r);
    if (r < 0) return r;
    g_instance = *instance;
    // fills every _next pointer, including those our own code needs first
    for (const char* name : { "xrCreateSession", "xrDestroySession", "xrCreateReferenceSpace", "xrCreateActionSpace", "xrDestroySpace", "xrLocateSpace", "xrLocateViews", "xrWaitFrame",
                              "xrEndFrame", "xrSyncActions", "xrSuggestInteractionProfileBindings", "xrGetCurrentInteractionProfile", "xrGetActionStateBoolean", "xrGetActionStateFloat",
                              "xrGetActionStateVector2f", "xrGetActionStatePose", "xrPollEvent" }) {
        PFN_void f = nullptr;
        if (GetProc(*instance, name, &f) < 0 || !f) { Log("missing %s", name); return XR_ERROR_INITIALIZATION_FAILED; }
    }
    g_next(*instance, "xrPathToString", reinterpret_cast<PFN_void*>(&xrPathToString_next));
    g_next(*instance, "xrStringToPath", reinterpret_cast<PFN_void*>(&xrStringToPath_next));
    xrStringToPath_next(*instance, "/user/hand/left", &g_handPath[LEFT]);
    xrStringToPath_next(*instance, "/user/hand/right", &g_handPath[RIGHT]);
    xrStringToPath_next(*instance, "/interaction_profiles/oculus/touch_controller", &g_touchProfile);
    static bool started = false;
    if (!started && !g_testing && g_enabled) { started = true; std::thread(InputThread).detach(); }
    return r;
}

extern "C" __declspec(dllexport) XrResult XRAPI xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo* loader, const char*, XrNegotiateApiLayerRequest* request) {
    if (!loader || !request || loader->minInterface > 1 || loader->maxInterface < 1) return XR_ERROR_INITIALIZATION_FAILED;
    request->interfaceVersion = 1; request->api = loader->maxApi; request->getProc = GetProc; request->create = CreateInstance;
    Log("layer loaded");
    return XR_SUCCESS;
}

// ---------- for the test program ----------
extern "C" __declspec(dllexport) void KbmTest(int what, int a, int b) {
    std::lock_guard<std::mutex> lock(g_mutex);
    switch (what) {
    case 0: g_testing = true; g_menu = false; g_toggleGrip = a != 0; g_gunHeld = b; break;
    case 1: if (a >= 1000) g_force[(a / 100) & 1][a % 100 % PART_COUNT] = b != 0; else Key(a, b != 0); break;   // 1001: left squeeze, 1104: right primary
    case 2: g_mouseX += a; g_mouseY += b; break;
    case 3: g_menu = a != 0; g_titan = b != 0; break;
    case 4: g_startup = a; g_gunTilt = float(b); break;
    case 5: g_cfg.steady = float(a); break;
    case 6: g_gunKey = a == 2 ? "mp_weapon_rspn101" : a ? "mp_weapon_test" : ""; LoadTune(); break;
    case 7: g_tuneRow = a; break;
    case 8: g_magOut = a != 0; g_magLit = b != 0; break;   // what the companion would say about the magazine
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module; DisableThreadLibraryCalls(module);
        wchar_t path[MAX_PATH]; GetModuleFileNameW(module, path, MAX_PATH);
        g_dir = path; g_dir.resize(g_dir.find_last_of(L'\\')); g_ini = g_dir + L"\\kbm-vr.ini";
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); const wchar_t* name = wcsrchr(exe, L'\\') + 1;
        g_enabled = !_wcsicmp(name, L"Titanfall2VRLauncher.exe") || !_wcsicmp(name, L"Titanfall2.exe") || !_wcsicmp(name, L"kbm-test.exe");
        g_active = g_enabled; g_sim = GetEnvironmentVariableW(L"KBM_VR_SIM", nullptr, 0) > 0;
        if (g_enabled) {   // our thread and window hook must never be unloaded
            HMODULE pinned; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&g_module), &pinned);
        }
        LoadConfig();
    }
    return TRUE;
}
