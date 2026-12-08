#include <windows.h>
#include "glapi.h"
#include <cpuid.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bench.h"
#include "console.h"
#include "daytime.h"
#include "gpuprof.h"
#include "metrics.h"
#include "glsun.h"
#include "regions.h"
#include "shadowcost.h"
#include "u9gl_version.h"
#include "../common/buildid.h"
#include "../common/perfclock.h"
#include "../common/symbols.h"
#include "../common/u9time.h"
#include "../fix/fixmem.h"
#include "../injection/config.h"
#include "../fix/gold.h"
#include "../telemetry/publisher.h"

void u9log_line(const char *fmt, ...);
int  u9gl_dump_frame_to(const char *path);

#define APP_PTR         0x00850228u
#define APP_CAMERA      0xBCu
#define APP_CAMMGR      0xC0u
#define CAM_YAW         0x140u
#define CAM_PITCH       0x144u
#define MGR_YAW         0x44u
#define MGR_PITCH       0x4Cu
#define AVATAR_CONTROL  0x0131F668u

#define MAX_STEPS       128
#define MAX_ROWS        16384
#define ARRIVE_MS       90000u
#define ARRIVE_XY       256
#define HERE_SETTLE_MS  2000u
#define VIEW_EPS        0.0005f
#define LOOK_PITCH      1.2f
#define LOOK_PI         3.14159265f

unsigned g_u9bCount[U9B_CNT_N];

typedef void (__attribute__((thiscall)) *FloatFn)(void *self, float v);
typedef void (__attribute__((thiscall)) *HeadingFn)(void *self, float yaw, int flag);

typedef struct {
    char     name[32];
    int      num;
    int      map, x, y, z;
    float    yaw, pitch, myaw, mpitch;
    int      hasView;
    int      time;
    int      key;
    int      keepWeather;
    unsigned warmMs, recordMs;
    unsigned lookMs;
} Spot;

enum { STEP_SPOT, STEP_CMD };
typedef struct {
    int  type;
    Spot spot;
    char cmd[120];
} Step;

typedef struct {
    uint32_t eframe;
    float    t_ms, frame_ms, engine_ms, present_ms;
    float    sec[U9B_SEC_N];
    float    mcycles;
    uint32_t draws, verts;
    uint32_t cnt[U9B_CNT_N];
    uint32_t gpu_frame;
    float    gpu_ms, gpu_scene, gpu_sun, gpu_pool;
    float    yaw, pitch;
} Row;

enum { ST_IDLE, ST_TRAVEL, ST_ARRIVE, ST_WARM, ST_RECORD, ST_HERE_WAIT, ST_STARTING, ST_LOOK };

static void (*g_out)(const char *fmt, ...);

static struct {
    int      state;
    int      here;
    int      goOnly;
    char     label[40];
    char     dir[MAX_PATH];
    Step     step[MAX_STEPS];
    int      nSteps, cur, pass, passes;
    int      timeHeld;
    int      keyDown;
    DWORD    keyCheckAt;
    int      keyRetried;
    int      vsyncSet, vsyncWas;
    unsigned warmMs, recordMs;
    int      dump;
    DWORD    due;
    int      dumpNow;
    int      segments, skipped;
    int      viewSet, viewChecked;
    DWORD    lookStart;
    Row     *rows;
    unsigned nRows;
    uint64_t segQpc;
    char     segName[80];
    int      segMap, segX, segY, segZ;
    U9Sun    segSun;
    int      segSunOk;
    int      viewMoves;
} B;

static char     g_hereDir[MAX_PATH];
static int      g_hereSeq;

static uint64_t g_enter, g_lastExit, g_lastCycles;
static uint64_t g_sec[U9B_SEC_N];
static uint64_t g_lastGpuFrame;
static int      g_gpuScene = -2, g_gpuSun, g_gpuPool;

typedef BOOL (WINAPI *QtctFn)(HANDLE, PULONG64);
static QtctFn   g_qtct;
static int      g_qtctTried;

static double qms(uint64_t t) { return (double)t * 1000.0 / (double)u9perf_frequency(); }

static uint64_t thread_cycles(void)
{
    ULONG64 c = 0;
    if (!g_qtctTried) {
        g_qtctTried = 1;
        g_qtct = (QtctFn)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "QueryThreadCycleTime");
    }
    if (g_qtct) g_qtct(GetCurrentThread(), &c);
    return (uint64_t)c;
}

static void own_dir(char *out, size_t cap)
{
    HMODULE self = 0;
    char *slash;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)(void *)own_dir, &self);
    GetModuleFileNameA(self, out, (DWORD)cap);
    slash = strrchr(out, '\\');
    if (slash) slash[1] = 0;
}

static int valid_name(const char *n)
{
    if (!*n || strlen(n) >= sizeof B.step[0].spot.name) return 0;
    for (; *n; n++)
        if (!((*n >= 'a' && *n <= 'z') || (*n >= 'A' && *n <= 'Z') ||
              (*n >= '0' && *n <= '9') || *n == '_' || *n == '-')) return 0;
    return 1;
}

static void safe_label(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; *src && i + 1 < cap; src++)
        dst[i++] = ((*src >= 'a' && *src <= 'z') || (*src >= 'A' && *src <= 'Z') ||
                    (*src >= '0' && *src <= '9') || *src == '-' || *src == '.') ? *src : '_';
    dst[i] = 0;
}

static uintptr_t app_field(uintptr_t off)
{
    uintptr_t app = readable4(APP_PTR) ? rd32(APP_PTR) : 0;
    return (app && readable4(app + off)) ? rd32(app + off) : 0;
}

static float rdf(uintptr_t p) { return *(const volatile float *)p; }

static int view_calls_ok(void)
{
    static int ok = -1;
    static const unsigned char yawBytes[]  = { 0x83, 0xEC, 0x0C, 0xD9, 0x44, 0x24, 0x10, 0x56, 0x8B, 0xF1, 0xD8, 0x86, 0x40, 0x01 };
    static const unsigned char pitchBytes[] = { 0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x10, 0x56, 0x8B, 0xF1, 0x8B, 0x8E, 0x40, 0x01 };
    static const unsigned char heading[] = { 0x8B, 0x44, 0x24, 0x08, 0x85, 0xC0, 0x74, 0x15, 0xA1, 0x28, 0x02, 0x85, 0x00 };
    static const unsigned char ctlPitch[] = { 0xA1, 0x28, 0x02, 0x85, 0x00, 0x8B, 0x54, 0x24, 0x04, 0x8B, 0x88, 0xC0, 0x00, 0x00, 0x00, 0x89, 0x51, 0x4C };
    if (ok >= 0) return ok;
    ok = u9build_is_exact() && u9sym(U9SYM_CAMERA_ADD_YAW) && u9sym(U9SYM_CAMERA_SET_PITCH) &&
         u9sym(U9SYM_AVATARCONTROL_SET_HEADING) && u9sym(U9SYM_AVATARCONTROL_SET_PITCH) &&
         !memcmp((const void *)u9sym(U9SYM_CAMERA_ADD_YAW), yawBytes, sizeof yawBytes) &&
         !memcmp((const void *)u9sym(U9SYM_CAMERA_SET_PITCH), pitchBytes, sizeof pitchBytes) &&
         !memcmp((const void *)u9sym(U9SYM_AVATARCONTROL_SET_HEADING), heading, sizeof heading) &&
         !memcmp((const void *)u9sym(U9SYM_AVATARCONTROL_SET_PITCH), ctlPitch, sizeof ctlPitch);
    u9log_line("BENCH view calls %s", ok ? "checked: the camera can be turned" : "NOT as expected - spots are reached, the view is not set");
    return ok;
}

static int view_read(float *yaw, float *pitch, float *myaw, float *mpitch)
{
    uintptr_t cam = app_field(APP_CAMERA), mgr = app_field(APP_CAMMGR);
    if (!cam || !mgr || !readable4(cam + CAM_PITCH) || !readable4(mgr + MGR_PITCH)) return 0;
    *yaw = rdf(cam + CAM_YAW);
    *pitch = rdf(cam + CAM_PITCH);
    *myaw = rdf(mgr + MGR_YAW);
    *mpitch = rdf(mgr + MGR_PITCH);
    return 1;
}

static int view_off(const Spot *s)
{
    float y, p, my, mp;
    if (!view_read(&y, &p, &my, &mp)) return 0;
    return fabsf(y - s->yaw) > VIEW_EPS || fabsf(p - s->pitch) > VIEW_EPS ||
           fabsf(my - s->myaw) > VIEW_EPS || fabsf(mp - s->mpitch) > VIEW_EPS;
}

static int view_set(const Spot *s)
{
    uintptr_t cam = app_field(APP_CAMERA);
    uintptr_t ctl = readable4(AVATAR_CONTROL) ? rd32(AVATAR_CONTROL) : 0;
    float y, p, my, mp;
    if (!cam || !ctl || !view_calls_ok() || !view_read(&y, &p, &my, &mp)) return 0;
    ((FloatFn)u9sym(U9SYM_CAMERA_ADD_YAW))((void *)cam, s->yaw - y);
    ((FloatFn)u9sym(U9SYM_CAMERA_SET_PITCH))((void *)cam, s->pitch);
    ((HeadingFn)u9sym(U9SYM_AVATARCONTROL_SET_HEADING))((void *)ctl, s->myaw, 0);
    ((FloatFn)u9sym(U9SYM_AVATARCONTROL_SET_PITCH))((void *)ctl, s->mpitch);
    return 1;
}

static void spot_aim(const Spot *s, float t)
{
    static const float kt[] = { 0.0f, 0.10f, 0.25f, 0.33f, 0.50f, 0.60f, 0.75f, 0.83f, 1.0f };
    static const float ky[] = { 0.0f, 0.0f,  0.0f,  0.0f,  1.0f,  1.0f,  1.0f,  1.0f,  2.0f };
    static const float kp[] = { 0.0f, 1.0f, -1.0f,  0.0f,  0.0f,  1.0f, -1.0f,  0.0f,  0.0f };
    Spot v = *s;
    float f, dy, p;
    int i = 0;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    while (i < 7 && t > kt[i + 1]) i++;
    f = (t - kt[i]) / (kt[i + 1] - kt[i]);
    dy = (ky[i] + (ky[i + 1] - ky[i]) * f) * LOOK_PI;
    p = (kp[i] + (kp[i + 1] - kp[i]) * f) * LOOK_PITCH;
    v.yaw = s->yaw + dy;
    v.myaw = s->myaw + dy;
    while (v.yaw > LOOK_PI) v.yaw -= 2.0f * LOOK_PI;
    while (v.myaw > LOOK_PI) v.myaw -= 2.0f * LOOK_PI;
    v.pitch = p;
    v.mpitch = s->mpitch + (p - s->pitch);
    if (v.pitch > 1.5f) v.pitch = 1.5f;
    if (v.pitch < -1.5f) v.pitch = -1.5f;
    view_set(&v);
}

static int key_parse(const char *s)
{
    static const struct { const char *name; int vk; } names[] = {
        { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT },
        { "space", VK_SPACE }, { "shift", VK_SHIFT }, { "ctrl", VK_CONTROL },
    };
    unsigned i;
    if (s[0] && !s[1]) {
        char c = s[0];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
    }
    for (i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!_stricmp(s, names[i].name)) return names[i].vk;
    return 0;
}

static void key_send(int vk, int down)
{
    HWND w = u9console_game_window();
    UINT sc = MapVirtualKeyA((UINT)vk, 0 );
    LPARAM lp = (LPARAM)(1u | (sc << 16) | (down ? 0u : (3u << 30)));
    if (w) PostMessageA(w, down ? WM_KEYDOWN : WM_KEYUP, (WPARAM)vk, lp);
}

static void key_release(void)
{
    if (!B.keyDown) return;
    key_send(B.keyDown, 0);
    u9log_line("BENCH key 0x%02X up", B.keyDown);
    B.keyDown = 0;
}

static void script_path(char *out, size_t cap)
{
    own_dir(out, cap);
    strncat(out, "u9gl_bench.txt", cap - strlen(out) - 1);
}

static int parse_hms(const char *s)
{
    int h = 0, m = 0, sec = 0, n = sscanf(s, "%d:%d:%d", &h, &m, &sec);
    if (n < 1 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59) return -1;
    return h * 3600 + m * 60 + sec;
}

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static int parse_spot(char *rest, Spot *s, unsigned warmMs, unsigned recordMs, unsigned lookMs, const char **why)
{
    char *tok, *save = NULL;
    int view = 0;
    memset(s, 0, sizeof *s);
    s->time = -1;
    s->warmMs = warmMs;
    s->recordMs = recordMs;
    s->lookMs = lookMs;
    if (!(tok = strtok_r(rest, " \t", &save)) || !valid_name(tok)) { *why = "a spot needs a name (letters, digits, _ -)"; return 0; }
    strcpy(s->name, tok);
    if (!(tok = strtok_r(NULL, " \t", &save)) || sscanf(tok, "%d", &s->map) != 1) { *why = "no map"; return 0; }
    if (!(tok = strtok_r(NULL, " \t", &save)) || sscanf(tok, "%d,%d,%d", &s->x, &s->y, &s->z) != 3) { *why = "no x,y,z"; return 0; }
    while ((tok = strtok_r(NULL, " \t", &save)) != NULL) {
        char *eq = strchr(tok, '=');
        float f;
        if (!eq) { *why = "a word without =, after the position"; return 0; }
        *eq++ = 0;
        if (!strcmp(tok, "time")) {
            if ((s->time = parse_hms(eq)) < 0) { *why = "time= is not hh:mm[:ss]"; return 0; }
            continue;
        }
        if (!strcmp(tok, "weather")) {
            if (!strcmp(eq, "keep")) s->keepWeather = 1;
            else if (!strcmp(eq, "calm")) s->keepWeather = 0;
            else { *why = "weather= is calm or keep"; return 0; }
            continue;
        }
        if (!strcmp(tok, "key")) {
            if (!(s->key = key_parse(eq))) { *why = "key= is a letter, a digit, or up down left right space shift ctrl"; return 0; }
            continue;
        }
        if (!strcmp(tok, "look")) {
            int v = atoi(eq);
            if (v < 0 || v > 120) { *why = "look= 0-120"; return 0; }
            s->lookMs = (unsigned)v * 1000u;
            continue;
        }
        if (!strcmp(tok, "warm") || !strcmp(tok, "record")) {
            int v = atoi(eq);
            if (v < 0 || v > 300 || (!strcmp(tok, "record") && v < 1)) { *why = "warm= 0-300, record= 1-300"; return 0; }
            if (tok[0] == 'w') s->warmMs = (unsigned)v * 1000u; else s->recordMs = (unsigned)v * 1000u;
            continue;
        }
        if (sscanf(eq, "%f", &f) != 1) { *why = "a view value is not a number"; return 0; }
        if (!strcmp(tok, "yaw")) { s->yaw = f; view |= 1; }
        else if (!strcmp(tok, "pitch")) { s->pitch = f; view |= 2; }
        else if (!strcmp(tok, "myaw")) { s->myaw = f; view |= 4; }
        else if (!strcmp(tok, "mpitch")) { s->mpitch = f; view |= 8; }
        else { *why = "unknown setting (yaw pitch myaw mpitch time warm record look key weather)"; return 0; }
    }
    s->hasView = view == 15;
    return 1;
}

static int script_load(Step *out, int cap, unsigned warmMs, unsigned recordMs, int quiet)
{
    char path[MAX_PATH], line[512];
    FILE *f;
    int n = 0, ln = 0, spots = 0;
    unsigned lookMs = 0;
    script_path(path, sizeof path);
    if (!(f = fopen(path, "r"))) return 0;
    while (fgets(line, sizeof line, f)) {
        char *s = line, *hash, *rest;
        const char *why = NULL;
        ln++;
        if ((hash = strchr(s, '#')) != NULL) *hash = 0;
        s = trim(s);
        if (!*s) continue;
        rest = s;
        while (*rest && *rest != ' ' && *rest != '\t') rest++;
        if (*rest) *rest++ = 0;
        rest = trim(rest);
        if (n >= cap) why = "too many steps";
        else if (!strcmp(s, "warm") || !strcmp(s, "record")) {
            int v = atoi(rest);
            if (!*rest || v < 0 || v > 300 || (s[0] == 'r' && v < 1)) why = "warm 0-300, record 1-300";
            else { if (s[0] == 'w') warmMs = (unsigned)v * 1000u; else recordMs = (unsigned)v * 1000u; continue; }
        } else if (!strcmp(s, "look")) {
            int v = atoi(rest);
            if (!*rest || v < 0 || v > 120) why = "look 0-120";
            else { lookMs = (unsigned)v * 1000u; continue; }
        } else if (!strcmp(s, "cmd")) {
            if (!*rest) why = "cmd needs a console line";
            else {
                out[n].type = STEP_CMD;
                snprintf(out[n].cmd, sizeof out[n].cmd, "%s", rest);
                n++;
                continue;
            }
        } else if (!strcmp(s, "spot")) {
            if (parse_spot(rest, &out[n].spot, warmMs, recordMs, lookMs, &why)) {
                out[n].type = STEP_SPOT;
                out[n].spot.num = ++spots;
                n++;
                continue;
            }
        } else {
            why = "not warm, record, look, spot or cmd";
        }
        if (!quiet && g_out) g_out("u9gl_bench.txt line %d: %s", ln, why);
        u9log_line("BENCH u9gl_bench.txt line %d: %s", ln, why);
        fclose(f);
        return -1;
    }
    fclose(f);
    return n;
}

static int spot_find(const char *name, Spot *s)
{
    static Step all[MAX_STEPS];
    int n = script_load(all, MAX_STEPS, 10000u, 20000u, 1), i;
    for (i = 0; i < n; i++)
        if (all[i].type == STEP_SPOT && !_stricmp(all[i].spot.name, name)) { *s = all[i].spot; return 1; }
    return 0;
}

static int script_put(const char *name, const char *line_text)
{
    char path[MAX_PATH], tmp[MAX_PATH + 8], line[512];
    FILE *in, *out;
    int done = 0;
    size_t nl = strlen(name);
    script_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (!(out = fopen(tmp, "w"))) return 0;
    if ((in = fopen(path, "r")) != NULL) {
        while (fgets(line, sizeof line, in)) {
            char *s = trim(line);
            if (!done && !strncmp(s, "spot", 4) && (s[4] == ' ' || s[4] == '\t')) {
                char *nm = s + 4;
                while (*nm == ' ' || *nm == '\t') nm++;
                if (!_strnicmp(nm, name, nl) && (nm[nl] == ' ' || nm[nl] == '\t' || !nm[nl])) {
                    if (line_text) fprintf(out, "%s\n", line_text);
                    done = 1;
                    continue;
                }
            }
            fprintf(out, "%s\n", s);
        }
        fclose(in);
    } else {
        fprintf(out, "# u9gl_bench.txt - the benchmark route, read top to bottom by `bench run` (bench.c).\n"
                     "#   warm <s> | record <s>   defaults for the spots below\n"
                     "#   spot <name> <map> <x>,<y>,<z> yaw= pitch= myaw= mpitch= [time=hh:mm] [warm=s] [record=s] [key=W]\n"
                     "#   cmd <console line>      run when reached, as if typed\n");
    }
    if (!done && line_text) { fprintf(out, "%s\n", line_text); done = 2; }
    fclose(out);
    if (!done) { DeleteFileA(tmp); return 0; }
    if (!MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(tmp); return 0; }
    return done;
}

static void cmd_mark(const char *name)
{
    char line[256];
    int x, y, z, now, map = u9console_current_map(), r;
    float yaw, pitch, myaw, mpitch;
    if (!valid_name(name)) { g_out("usage: bench mark <name>  (letters, digits, _ and -, under 32)"); return; }
    if (map < 0 || !u9avatar_position(&x, &y, &z)) { g_out("no world is loaded"); return; }
    if (!view_read(&yaw, &pitch, &myaw, &mpitch)) { g_out("the camera cannot be read"); return; }
    if (!u9daytime_read(&now, NULL)) now = -1;
    snprintf(line, sizeof line, "spot %s %d %d,%d,%d yaw=%.6f pitch=%.6f myaw=%.6f mpitch=%.6f", name, map, x, y, z,
             yaw, pitch, myaw, mpitch);
    if (now >= 0)
        snprintf(line + strlen(line), sizeof line - strlen(line), " time=%02d:%02d", now / 3600, now / 60 % 60);
    if (!(r = script_put(name, line))) { g_out("could not write u9gl_bench.txt beside the DLL"); return; }
    g_out("%s '%s': map %d at %d,%d,%d, yaw %.3f pitch %.3f, time %02d:%02d", r == 1 ? "replaced" : "added",
          name, map, x, y, z, yaw, pitch, now < 0 ? 0 : now / 3600, now < 0 ? 0 : now / 60 % 60);
}

static void cmd_list(void)
{
    static Step all[MAX_STEPS];
    int n = script_load(all, MAX_STEPS, 10000u, 20000u, 0), i;
    if (n < 0) return;
    if (!n) { g_out("no script - stand and look where you want, then bench mark <name>"); return; }
    for (i = 0; i < n; i++) {
        const Spot *s = &all[i].spot;
        if (all[i].type == STEP_CMD) { g_out("      cmd %s", all[i].cmd); continue; }
        if (s->time >= 0)
            g_out("  %2d %-16s map %d %s at %d,%d,%d%s, time %02d:%02d, look %u s, warm %u s, record %u s", s->num, s->name,
                  s->map, u9regions_name(s->map), s->x, s->y, s->z, s->hasView ? "" : ", view as it comes",
                  s->time / 3600, s->time / 60 % 60, s->lookMs / 1000u, s->warmMs / 1000u, s->recordMs / 1000u);
        else
            g_out("  %2d %-16s map %d %s at %d,%d,%d%s, time running, look %u s, warm %u s, record %u s", s->num, s->name,
                  s->map, u9regions_name(s->map), s->x, s->y, s->z, s->hasView ? "" : ", view as it comes",
                  s->lookMs / 1000u, s->warmMs / 1000u, s->recordMs / 1000u);
    }
    for (i = 0; i < n; i++)
        if (all[i].type == STEP_SPOT && all[i].spot.key)
            g_out("  %s holds key 0x%02X through its recording", all[i].spot.name, all[i].spot.key);
    g_out("u9gl_bench.txt beside the DLL - edit it by hand. warm/record shown with 10/20 where the file sets none");
}

static void cmd_forget(const char *name)
{
    Spot s;
    if (!spot_find(name, &s)) { g_out("no spot called '%s' - bench list", name); return; }
    if (script_put(s.name, NULL) != 1) { g_out("could not rewrite u9gl_bench.txt"); return; }
    g_out("forgot '%s'", s.name);
}

static void stamp_line(FILE *f, const char *k, const char *fmt, ...)
{
    va_list ap;
    fprintf(f, "%s = ", k);
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
}

static void cpu_brand(char out[49])
{
    unsigned r[12], a, b, c, d, i;
    out[0] = 0;
    if (!__get_cpuid(0x80000000u, &a, &b, &c, &d) || a < 0x80000004u) return;
    for (i = 0; i < 3; i++) __get_cpuid(0x80000002u + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
    memcpy(out, r, 48);
    out[48] = 0;
}

static void os_version(char *out, size_t cap)
{
    typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOW *);
    typedef const char *(__attribute__((cdecl)) *WineFn)(void);
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    RtlGetVersionFn rv = nt ? (RtlGetVersionFn)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    WineFn wine = nt ? (WineFn)(void *)GetProcAddress(nt, "wine_get_version") : NULL;
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (rv) rv(&v);
    snprintf(out, cap, "Windows %lu.%lu.%lu%s%s", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber,
             wine ? ", Wine " : "", wine ? wine() : "");
}

static void copy_ini(const char *dir, const char *name)
{
    char from[MAX_PATH], to[MAX_PATH];
    own_dir(from, sizeof from);
    strncat(from, name, sizeof from - strlen(from) - 1);
    snprintf(to, sizeof to, "%s%s", dir, name);
    CopyFileA(from, to, FALSE);
}

static int session_open(char *dir, size_t cap, const char *label, int surfW, int surfH,
                        int frameW, int frameH, int detached)
{
    char tmp[MAX_PATH], lab[40], s[160];
    SYSTEMTIME t;
    SYSTEM_INFO si;
    FILE *f;
    DWORD_PTR pm = 0, sm = 0;
    typedef int (WINAPI *GetIntervalFn)(void);
    GetIntervalFn gi = (GetIntervalFn)u9gl_getproc("wglGetSwapIntervalEXT");
    LPCH env;
    if (!GetTempPathA(sizeof tmp, tmp)) return 0;
    strncat(tmp, "u9gl_bench\\", sizeof tmp - strlen(tmp) - 1);
    CreateDirectoryA(tmp, NULL);
    GetLocalTime(&t);
    safe_label(lab, sizeof lab, *label ? label : "run");
    snprintf(dir, cap, "%s%04u%02u%02u_%02u%02u%02u_%s\\", tmp, t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond, lab);
    if (!CreateDirectoryA(dir, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;

    snprintf(tmp, sizeof tmp, "%ssession.txt", dir);
    if (!(f = fopen(tmp, "w"))) return 0;
    stamp_line(f, "label", "%s", label);
    stamp_line(f, "date", "%04u-%02u-%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    stamp_line(f, "u9gl", "%s", U9GL_VERSION_FULL);
    stamp_line(f, "u9exe", "%s%s", u9build_name(), u9build_is_exact() ? "" : " (not exact)");
    stamp_line(f, "pid", "%lu", GetCurrentProcessId());
    stamp_line(f, "gl_vendor", "%s", (const char *)glGetString(GL_VENDOR));
    stamp_line(f, "gl_renderer", "%s", (const char *)glGetString(GL_RENDERER));
    stamp_line(f, "gl_version", "%s", (const char *)glGetString(GL_VERSION));
    {
        typedef BOOL (WINAPI *SetIntervalFn)(int);
        SetIntervalFn si_ = (SetIntervalFn)u9gl_getproc("wglSwapIntervalEXT");
        int was = gi ? gi() : -1;

        if (si_ && gi && was != 0 && si_(0)) {
            B.vsyncSet = 1; B.vsyncWas = was;
            u9log_line("BENCH vsync off for the run (swap interval was %d)", was);
        }
        stamp_line(f, "swap_interval", "%d", gi ? gi() : -1);
        stamp_line(f, "swap_interval_before", "%d", was);
    }
    cpu_brand(s);
    stamp_line(f, "cpu", "%s", s);
    GetSystemInfo(&si);
    stamp_line(f, "cpus", "%lu", si.dwNumberOfProcessors);
    os_version(s, sizeof s);
    stamp_line(f, "os", "%s", s);
    GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
    stamp_line(f, "priority", "0x%lX", GetPriorityClass(GetCurrentProcess()));
    stamp_line(f, "affinity", "0x%lX of 0x%lX", (unsigned long)pm, (unsigned long)sm);
    stamp_line(f, "qpc_hz", "%llu", (unsigned long long)u9perf_frequency());
    thread_cycles();
    stamp_line(f, "thread_cycles", "%s", g_qtct ? "QueryThreadCycleTime" : "unavailable");
    stamp_line(f, "surface", "%dx%d", surfW, surfH);
    stamp_line(f, "frame", "%dx%d", frameW, frameH);
    stamp_line(f, "detached", "%d", detached);
    stamp_line(f, "rasterizer5", "%d", u9cfg_int("rasterizer5", 0));
    stamp_line(f, "glide_present", "%d", u9cfg_int("glide_present", 1));
    stamp_line(f, "overlay_page", "%d", u9metrics_overlay_page());
    stamp_line(f, "telemetry_groups", "0x%08X", (unsigned)u9telemetry_requested_groups());
    stamp_line(f, "shadow_cost", "%d", g_scostOn);
    if ((env = GetEnvironmentStringsA()) != NULL) {
        const char *e;
        for (e = env; *e; e += strlen(e) + 1)
            if (!_strnicmp(e, "U9GL_", 5)) stamp_line(f, "env", "%s", e);
        FreeEnvironmentStringsA(env);
    }
    fclose(f);
    copy_ini(dir, "u9gl.ini");
    copy_ini(dir, "u9gl.diag.ini");
    copy_ini(dir, "u9gl_bench.txt");
    u9log_line("BENCH session %s", dir);
    return 1;
}

static int cmp_float(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static float pct(const float *sorted, unsigned n, double q)
{
    unsigned i = (unsigned)(q * (double)(n - 1) + 0.5);
    return n ? sorted[i < n ? i : n - 1] : 0.0f;
}

static float median_of(unsigned off)
{
    static float tmp[MAX_ROWS];
    unsigned i;
    for (i = 0; i < B.nRows; i++) tmp[i] = *(const float *)((const char *)&B.rows[i] + off);
    qsort(tmp, B.nRows, sizeof tmp[0], cmp_float);
    return pct(tmp, B.nRows, 0.5);
}

#define KEY_CHECK_MS   2000u
#define KEY_MOVED_MIN  64

static void segment_begin(const char *name)
{
    B.nRows = 0;
    B.viewMoves = 0;
    B.segQpc = 0;
    if (name != B.segName) snprintf(B.segName, sizeof B.segName, "%s", name);
    B.segMap = u9console_current_map();
    if (!u9avatar_position(&B.segX, &B.segY, &B.segZ)) B.segX = B.segY = B.segZ = 0;
    B.segSunOk = u9sun_read(&B.segSun);
    B.state = ST_RECORD;
    if (!B.here && B.step[B.cur].spot.key) {
        B.keyDown = B.step[B.cur].spot.key;
        key_send(B.keyDown, 1);
        B.keyCheckAt = u9time_now() + KEY_CHECK_MS;
        u9log_line("BENCH key 0x%02X down for the recording; the game window is %s", B.keyDown,
                   GetForegroundWindow() == u9console_game_window() ? "in front" : "NOT in front");
    }
    u9log_line("BENCH record %s for %u ms", name, B.recordMs);
}

static void segment_write(void)
{
    char path[MAX_PATH * 2 + 32], base[MAX_PATH * 2];
    static float ft[MAX_ROWS];
    FILE *f;
    unsigned i, k, nr;
    float med, p95, p99, low1, worst;
    double sum = 0.0;
    static const char *secName[U9B_SEC_N] = { "flush_ms", "post_ms", "cubes_ms", "sun_ms", "overlay_ms", "swap_ms",
                                              "vq_ms", "glq_play_ms" };
    static const char *cntName[U9B_CNT_N] = { "tex_lookups", "tex_steps", "fog_lookups", "caster_walks",
                                              "caster_runs", "shadow_draws", "state_calls",
                                              "vq_readable4", "vq_tex", "vq_background", "vq_mousemap",
                                              "vq_hooks", "glq_recorded", "glq_bytes", "glq_plays",
                                              "glq_forced" };

    if (B.here) snprintf(base, sizeof base, "%shere_%02d_%s", B.dir, ++g_hereSeq, B.segName);
    else snprintf(base, sizeof base, "%sp%d_%02d_%s", B.dir, B.pass + 1, B.step[B.cur].spot.num, B.segName);
    if (B.dump) {
        snprintf(path, sizeof path, "%s.bmp", base);
        if (!u9gl_dump_frame_to(path)) u9log_line("BENCH dump failed: %s", path);
    }
    nr = B.nRows;
    if (!nr || nr > MAX_ROWS) { u9log_line("BENCH %s: no frames", B.segName); return; }

    for (i = 0; i < nr; i++) { ft[i] = B.rows[i].frame_ms; sum += ft[i]; }
    qsort(ft, nr, sizeof ft[0], cmp_float);
    med = pct(ft, nr, 0.5); p95 = pct(ft, nr, 0.95); p99 = pct(ft, nr, 0.99);
    worst = ft[nr - 1];
    {
        unsigned n = nr / 100 ? nr / 100 : 1;
        double s = 0.0;
        for (i = nr - n; i < nr; i++) s += ft[i];
        low1 = s > 0.0 ? (float)(1000.0 * n / s) : 0.0f;
    }

    snprintf(path, sizeof path, "%s.csv", base);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "# spot = %s\n# pass = %d\n# map = %d %s\n# avatar = %d,%d,%d\n", B.segName,
                B.here ? 0 : B.pass + 1, B.segMap, u9regions_name(B.segMap), B.segX, B.segY, B.segZ);
        if (B.segSunOk) fprintf(f, "# sun_time = %d\n# sun_elevation = %.2f\n", B.segSun.time, B.segSun.elevation);
        {
            int ex, ey, ez;
            if (u9avatar_position(&ex, &ey, &ez))
                fprintf(f, "# avatar_end = %d,%d,%d\n# moved = %.0f\n", ex, ey, ez,
                        sqrt((double)(ex - B.segX) * (ex - B.segX) + (double)(ey - B.segY) * (ey - B.segY)));
        }
        {
            U9Weather w;
            if (u9weather_read(&w))
                fprintf(f, "# weather = %s level %d storm %.3f fog_density %.3g\n", u9weather_held() ? "calm" : "kept",
                        w.level, w.storm, w.fogDensity);
        }
        fprintf(f, "# view_put_back = %d\n# time_held = %d\n# key = %d\n# rows = %u\n", B.viewMoves, u9daytime_held(),
                B.here ? 0 : B.step[B.cur].spot.key, B.nRows);
        fprintf(f, "eframe,t_ms,frame_ms,engine_ms,present_ms");
        for (k = 0; k < U9B_SEC_N; k++) fprintf(f, ",%s", secName[k]);
        fprintf(f, ",mcycles,draws,verts");
        for (k = 0; k < U9B_CNT_N; k++) fprintf(f, ",%s", cntName[k]);
        fprintf(f, ",gpu_frame,gpu_ms,gpu_scene_ms,gpu_sun_ms,gpu_pool_ms,yaw,pitch\n");
        for (i = 0; i < B.nRows; i++) {
            const Row *r = &B.rows[i];
            fprintf(f, "%u,%.3f,%.3f,%.3f,%.3f", r->eframe, r->t_ms, r->frame_ms, r->engine_ms, r->present_ms);
            for (k = 0; k < U9B_SEC_N; k++) fprintf(f, ",%.3f", r->sec[k]);
            fprintf(f, ",%.3f,%u,%u", r->mcycles, r->draws, r->verts);
            for (k = 0; k < U9B_CNT_N; k++) fprintf(f, ",%u", r->cnt[k]);
            if (r->gpu_frame) fprintf(f, ",%u,%.3f,%.3f,%.3f,%.3f", r->gpu_frame, r->gpu_ms, r->gpu_scene, r->gpu_sun, r->gpu_pool);
            else fprintf(f, ",0,,,,");
            fprintf(f, ",%.4f,%.4f\n", r->yaw, r->pitch);
        }
        fclose(f);
    } else {
        u9log_line("BENCH could not write %s", path);
    }

    {
        char line[400];
        snprintf(line, sizeof line,
                 "%-16s pass %d: %u frames, %.1f fps mean, frame ms median %.2f p95 %.2f p99 %.2f worst %.1f, "
                 "1%% low %.1f fps; median engine %.2f flush %.2f post %.2f swap %.2f; view put back %d",
                 B.segName, B.here ? 0 : B.pass + 1, B.nRows, sum > 0.0 ? 1000.0 * B.nRows / sum : 0.0,
                 med, p95, p99, worst, low1, median_of(offsetof(Row, engine_ms)),
                 median_of(offsetof(Row, sec) + U9B_SEC_FLUSH * sizeof(float)),
                 median_of(offsetof(Row, sec) + U9B_SEC_POST * sizeof(float)),
                 median_of(offsetof(Row, sec) + U9B_SEC_SWAP * sizeof(float)), B.viewMoves);
        u9log_line("BENCH %s", line);
        if (g_out) g_out("%s", line);
        snprintf(path, sizeof path, "%ssegments.txt", B.dir);
        if ((f = fopen(path, "a")) != NULL) { fprintf(f, "%s\n", line); fclose(f); }
    }
    B.segments++;
}

static void vsync_restore(void)
{
    typedef BOOL (WINAPI *SetIntervalFn)(int);
    SetIntervalFn si_;
    if (!B.vsyncSet) return;
    si_ = (SetIntervalFn)u9gl_getproc("wglSwapIntervalEXT");
    if (si_) si_(B.vsyncWas);
    u9log_line("BENCH swap interval back to %d", B.vsyncWas);
    B.vsyncSet = 0;
}

static void run_finish(const char *why)
{
    key_release();
    vsync_restore();
    u9log_line("BENCH %s: %d segments, %d spots skipped - %s", why, B.segments, B.skipped, B.dir);
    if (B.segments || B.skipped)
        u9console_notice("bench %s: %d segments, %d skipped - %s", why, B.segments, B.skipped, B.dir);
    if (B.rows) { VirtualFree(B.rows, 0, MEM_RELEASE); B.rows = NULL; }
    if (B.timeHeld) { u9daytime_free(); B.timeHeld = 0; }
    u9weather_hold(0);
    B.state = ST_IDLE;
}

static void next_spot(void)
{
    if (B.here) { run_finish("done"); return; }
    if (B.timeHeld) { u9daytime_free(); B.timeHeld = 0; }
    u9weather_hold(0);
    B.keyRetried = 0;
    if (++B.cur >= B.nSteps) { B.cur = 0; B.pass++; }
    if (B.pass >= B.passes) { run_finish("done"); return; }
    B.state = ST_TRAVEL;
}

static int rows_alloc(void)
{
    if (!B.rows) B.rows = (Row *)VirtualAlloc(NULL, MAX_ROWS * sizeof(Row), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    return B.rows != NULL;
}

static void tick(void)
{
    const Spot *s = &B.step[B.cur].spot;
    DWORD now = u9time_now();
    switch (B.state) {
    case ST_TRAVEL:
        if (B.step[B.cur].type == STEP_CMD) {
            u9log_line("BENCH cmd %s", B.step[B.cur].cmd);
            u9console_run(B.step[B.cur].cmd);
            next_spot();
            return;
        }
        if (u9console_travel_busy()) return;
        if (!u9console_travel(s->map, (float)s->x, (float)s->y, (float)s->z)) {
            u9log_line("BENCH %s: travel to map %d refused - skipped", s->name, s->map);
            B.skipped++;
            next_spot();
            return;
        }
        B.due = now + ARRIVE_MS;
        B.state = ST_ARRIVE;
        return;
    case ST_ARRIVE: {
        int x, y, z;
        if ((LONG)(now - B.due) >= 0) {
            u9log_line("BENCH %s: not there after %u s - skipped", s->name, ARRIVE_MS / 1000u);
            B.skipped++;
            next_spot();
            return;
        }
        if (u9console_travel_busy() || u9console_current_map() != s->map || !u9avatar_position(&x, &y, &z) ||
            abs(x - s->x) > ARRIVE_XY || abs(y - s->y) > ARRIVE_XY)
            return;
        B.viewSet = s->hasView ? view_set(s) : 0;
        if (s->time >= 0) {
            if (u9daytime_set(s->time) && !B.goOnly) B.timeHeld = u9daytime_hold(s->time);
            else if (!B.goOnly) u9log_line("BENCH %s: the time could not be set", s->name);
        }
        if (!s->keepWeather) {
            if (u9weather_calm() && !B.goOnly) u9weather_hold(1);
            else if (!B.goOnly) u9log_line("BENCH %s: the weather could not be calmed", s->name);
        }
        if (s->lookMs && B.viewSet) {
            B.lookStart = now;
            B.state = ST_LOOK;
            return;
        }
        if (s->lookMs) u9log_line("BENCH %s: look= needs the spot's view (yaw pitch myaw mpitch) - not looked around", s->name);
        if (B.goOnly) {
            B.goOnly = 0;
            B.state = ST_IDLE;
            u9console_notice("bench: at '%s'%s", s->name, B.viewSet ? ", view put back" : ", the view could not be set");
            return;
        }
        B.due = now + s->warmMs;
        B.recordMs = s->recordMs;
        B.state = ST_WARM;
        return;
    }
    case ST_LOOK:
        if (u9console_is_open()) { B.lookStart = now; return; }
        if ((DWORD)(now - B.lookStart) < s->lookMs) {
            spot_aim(s, (float)(now - B.lookStart) / (float)s->lookMs);
            return;
        }
        B.viewSet = view_set(s);
        u9log_line("BENCH %s: looked around for %u s, view put back", s->name, s->lookMs / 1000u);
        if (B.goOnly) {
            B.goOnly = 0;
            B.state = ST_IDLE;
            u9console_notice("bench: at '%s', looked around%s", s->name, B.viewSet ? ", view put back" : ", the view could not be set");
            return;
        }
        B.due = now + s->warmMs;
        B.recordMs = s->recordMs;
        B.state = ST_WARM;
        return;
    case ST_WARM:
        if (u9console_is_open()) { B.due = now + s->warmMs; return; }
        if (B.viewSet && view_off(s)) view_set(s);
        if ((LONG)(now - B.due) < 0) return;
        if (B.pass < 0) {
            u9log_line("BENCH %s settled", s->name);
            next_spot();
            return;
        }
        segment_begin(s->name);
        return;
    case ST_HERE_WAIT:
        if (u9console_is_open()) { B.due = now + HERE_SETTLE_MS; return; }
        if ((LONG)(now - B.due) < 0) return;
        segment_begin(B.segName);
        return;
    case ST_RECORD:
        if (u9console_is_open()) {
            u9log_line("BENCH %s: the console opened - the segment starts again", B.segName);
            key_release();
            B.nRows = 0;
            B.due = now + (B.here ? HERE_SETTLE_MS : s->warmMs);
            B.state = B.here ? ST_HERE_WAIT : ST_WARM;
            return;
        }
        if (!B.here && B.viewSet && view_off(s)) { view_set(s); B.viewMoves++; }
        if (B.keyDown && B.keyCheckAt && (LONG)(now - B.keyCheckAt) >= 0) {
            int x, y, z;
            B.keyCheckAt = 0;
            if (u9avatar_position(&x, &y, &z) && abs(x - B.segX) + abs(y - B.segY) < KEY_MOVED_MIN) {
                key_release();
                if (!B.keyRetried) {
                    B.keyRetried = 1;
                    u9log_line("BENCH %s: key held %u ms and the Avatar has not moved - the segment starts again",
                               B.segName, KEY_CHECK_MS);
                    segment_begin(B.segName);
                    return;
                }
                u9log_line("BENCH %s: the key moved nothing again - recorded standing still", B.segName);
            }
        }
        if (B.nRows >= MAX_ROWS || (B.segQpc && qms(g_lastExit - B.segQpc) >= (double)B.recordMs))
            B.dumpNow = 1;
        return;
    default:
        return;
    }
}

void u9bench_add(int sec, uint64_t qpcTicks)
{
    if ((unsigned)sec < U9B_SEC_N) g_sec[sec] += qpcTicks;
}

unsigned long u9bench_vq(int counter, const void *p, void *mbi)
{
    LARGE_INTEGER t0, t1;
    SIZE_T r;
    QueryPerformanceCounter(&t0);
    r = VirtualQuery(p, (MEMORY_BASIC_INFORMATION *)mbi, sizeof(MEMORY_BASIC_INFORMATION));
    QueryPerformanceCounter(&t1);
    g_sec[U9B_SEC_VQ] += (uint64_t)(t1.QuadPart - t0.QuadPart);
    if ((unsigned)counter < U9B_CNT_N) g_u9bCount[counter]++;
    return (unsigned long)r;
}

int u9bench_recording(void) { return B.state == ST_RECORD; }

void u9bench_present_enter(void)
{
    g_enter = u9perf_now();
}

static int   g_pendingSession;
static void  start_session(int surfW, int surfH, int frameW, int frameH, int detached);

void u9bench_before_swap(int surfW, int surfH, int frameW, int frameH, int detached)
{
    if (g_pendingSession) { g_pendingSession = 0; start_session(surfW, surfH, frameW, frameH, detached); }
    if (B.dumpNow) {
        B.dumpNow = 0;
        key_release();
        segment_write();
        next_spot();
    }
}

void u9bench_present_exit(void)
{
    uint64_t now = u9perf_now();
    unsigned k;
    if (B.state == ST_RECORD && g_lastExit && B.rows && B.nRows < MAX_ROWS && !B.dumpNow) {
        Row *r = &B.rows[B.nRows];
        const U9GLMetrics *m = u9metrics_current();
        const U9GpuState *g = u9gpu_state();
        uint64_t cyc = thread_cycles();
        float y, p, my, mp;
        if (!B.segQpc) B.segQpc = g_lastExit;
        memset(r, 0, sizeof *r);
        r->eframe = (uint32_t)m->frame_no;
        r->t_ms = (float)qms(now - B.segQpc);
        r->frame_ms = (float)qms(now - g_lastExit);
        r->engine_ms = g_enter > g_lastExit ? (float)qms(g_enter - g_lastExit) : 0.0f;
        r->present_ms = g_enter ? (float)qms(now - g_enter) : 0.0f;
        for (k = 0; k < U9B_SEC_N; k++) r->sec[k] = (float)qms(g_sec[k]);
        r->mcycles = g_lastCycles && cyc ? (float)((double)(cyc - g_lastCycles) / 1e6) : 0.0f;
        g_lastCycles = cyc;
        r->draws = (uint32_t)m->draw_calls_last;
        r->verts = (uint32_t)m->vertices_last;
        for (k = 0; k < U9B_CNT_N; k++) r->cnt[k] = g_u9bCount[k];
        if (g_gpuScene == -2) {
            g_gpuScene = u9gpu_find("scene");
            g_gpuSun = u9gpu_find("sun_shadows");
            g_gpuPool = u9gpu_find("pool_shadows");
        }
        if (g->have && g->latest.frame != g_lastGpuFrame) {
            const U9GpuSample *gs = &g->latest;
            g_lastGpuFrame = gs->frame;
            r->gpu_frame = (uint32_t)gs->frame;
            r->gpu_ms = (float)gs->frame_ms;
            if (g_gpuScene >= 0 && (gs->region_mask & (1u << g_gpuScene))) r->gpu_scene = (float)gs->region_ms[g_gpuScene];
            if (g_gpuSun >= 0 && (gs->region_mask & (1u << g_gpuSun))) r->gpu_sun = (float)gs->region_ms[g_gpuSun];
            if (g_gpuPool >= 0 && (gs->region_mask & (1u << g_gpuPool))) r->gpu_pool = (float)gs->region_ms[g_gpuPool];
        }
        if (view_read(&y, &p, &my, &mp)) { r->yaw = y; r->pitch = p; }
        B.nRows++;
    } else if (B.state != ST_IDLE) {
        g_lastCycles = thread_cycles();
    }
    memset(g_sec, 0, sizeof g_sec);
    memset(g_u9bCount, 0, sizeof g_u9bCount);
    g_lastExit = now;
    if (B.state != ST_IDLE) tick();
}

static char     g_runLabel[40];
static int      g_runHere;
static unsigned g_runHereMs;

static void start_session(int surfW, int surfH, int frameW, int frameH, int detached)
{
    if (!rows_alloc()) { if (g_out) g_out("bench: no memory for the rows"); B.state = ST_IDLE; return; }
    if (g_runHere) {
        if (!g_hereDir[0] && !session_open(g_hereDir, sizeof g_hereDir, "here", surfW, surfH, frameW, frameH, detached)) {
            if (g_out) g_out("bench: the session folder could not be made");
            B.state = ST_IDLE;
            return;
        }
        strcpy(B.dir, g_hereDir);
        B.here = 1;
        B.goOnly = 0;
        B.recordMs = g_runHereMs;
        B.dump = 1;
        B.due = u9time_now() + HERE_SETTLE_MS;
        B.state = ST_HERE_WAIT;
        return;
    }
    if (!session_open(B.dir, sizeof B.dir, g_runLabel, surfW, surfH, frameW, frameH, detached)) {
        if (g_out) g_out("bench: the session folder could not be made");
        B.state = ST_IDLE;
        return;
    }
    B.here = 0;
    B.goOnly = 0;
    B.state = ST_TRAVEL;
}

static void cmd_run(char *args)
{
    char *tok = strtok(args, " ");
    int vals[3] = { 2, 10, 20 }, i = 0;
    g_runLabel[0] = 0;
    if (tok && !(tok[0] >= '0' && tok[0] <= '9')) { snprintf(g_runLabel, sizeof g_runLabel, "%s", tok); tok = strtok(NULL, " "); }
    for (; tok && i < 3; tok = strtok(NULL, " "), i++) vals[i] = atoi(tok);
    if (vals[0] < 1 || vals[0] > 20 || vals[1] < 0 || vals[1] > 300 || vals[2] < 1 || vals[2] > 120) {
        g_out("usage: bench run [<label>] [passes 1-20] [warm-up s 0-300] [record s 1-120]");
        return;
    }
    B.nSteps = script_load(B.step, MAX_STEPS, (unsigned)vals[1] * 1000u, (unsigned)vals[2] * 1000u, 0);
    if (B.nSteps < 0) return;
    {
        int k, spots = 0, secs = 0, settle = 0;
        for (k = 0; k < B.nSteps; k++)
            if (B.step[k].type == STEP_SPOT) {
                spots++;
                secs += (int)((B.step[k].spot.warmMs + B.step[k].spot.recordMs) / 1000u) + 10;
                settle += (int)(B.step[k].spot.warmMs / 1000u) + 10;
            }
        if (!spots) { g_out("no spots in u9gl_bench.txt - bench mark <name> first"); return; }
        g_out("bench run '%s': %d spots x %d passes, after one settle pass - about %d min. Close the console"
              " and keep hands off the mouse; a notice says when it is done.", g_runLabel[0] ? g_runLabel : "run",
              spots, vals[0], (secs * vals[0] + settle + 59) / 60);
    }
    B.passes = vals[0]; B.warmMs = (unsigned)vals[1] * 1000u; B.recordMs = (unsigned)vals[2] * 1000u;
    B.dump = 1; B.cur = 0; B.pass = -1; B.segments = 0; B.skipped = 0; B.dumpNow = 0; B.timeHeld = 0;
    g_runHere = 0;
    g_pendingSession = 1;
    B.state = ST_STARTING;
}

static void cmd_here(char *args)
{
    char *tok = strtok(args, " ");
    int sec = 15;
    if (tok && tok[0] >= '0' && tok[0] <= '9') { sec = atoi(tok); tok = strtok(NULL, " "); }
    if (sec < 1 || sec > 120) { g_out("usage: bench here [seconds 1-120] [<label>]"); return; }
    safe_label(B.segName, sizeof B.segName, tok ? tok : "here");
    g_runHere = 1;
    g_runHereMs = (unsigned)sec * 1000u;
    B.segments = 0; B.skipped = 0; B.dumpNow = 0;
    g_pendingSession = 1;
    B.state = ST_STARTING;
    g_out("bench here '%s': %d s from 2 s after the console closes, where you stand; hands off the mouse",
          B.segName, sec);
}

static void cmd_go(const char *name)
{
    Spot s;
    if (!spot_find(name, &s)) { g_out("no spot called '%s' - bench list", name); return; }
    if (B.state != ST_IDLE) { g_out("a run is under way - bench stop first"); return; }
    if (!u9console_travel(s.map, (float)s.x, (float)s.y, (float)s.z)) { g_out("travel refused"); return; }
    B.step[0].type = STEP_SPOT; B.step[0].spot = s; B.nSteps = 1; B.cur = 0; B.pass = 0; B.passes = 0;
    B.here = 0; B.warmMs = 0; B.recordMs = 0; B.goOnly = 1;
    B.due = u9time_now() + ARRIVE_MS;
    B.state = ST_ARRIVE;
    B.dir[0] = 0;
    g_out("going to '%s'; the view%s is put back on arrival", s.name, s.time >= 0 ? " and the time" : "");
}

void u9bench_command(const char *arg, void (*out)(const char *fmt, ...))
{
    char buf[160], *w, *rest;
    g_out = out;
    snprintf(buf, sizeof buf, "%s", arg ? arg : "");
    w = buf;
    rest = w;
    while (*rest && *rest != ' ') rest++;
    if (*rest) *rest++ = 0;
    while (*rest == ' ') rest++;

    if (!*w || !strcmp(w, "help")) {
        out("bench mark <name>      store this spot, the camera's view and the time (a line in u9gl_bench.txt)");
        out("bench list | forget <name> | go <name>   the stored spots; go travels and puts the view back");
        out("bench run [<label>] [passes] [warm-up s] [record s]   the script top to bottom, each pass (2, 10, 20)");
        out("  u9gl_bench.txt: warm <s> | record <s> | spot <name> <map> <x,y,z> [yaw= pitch= myaw= mpitch= time= warm= record= key=] | cmd <line>");
        out("bench here [seconds] [<label>]   record where you stand, no travel (A/B a console switch)");
        out("bench stop | status   end a run (what was recorded is kept)");
        out("writes %%TEMP%%\\u9gl_bench\\<date>_<time>_<label>\\ - tools/bench_report.py reads it");
        out("before a run: vsync off, overlay off, dashboard closed, compare mode off; record in a normal run");
    } else if (!strcmp(w, "mark")) {
        cmd_mark(rest);
    } else if (!strcmp(w, "list")) {
        cmd_list();
    } else if (!strcmp(w, "forget")) {
        cmd_forget(rest);
    } else if (!strcmp(w, "go")) {
        cmd_go(rest);
    } else if (!strcmp(w, "run")) {
        if (B.state != ST_IDLE) { out("a run is under way - bench stop first"); return; }
        cmd_run(rest);
    } else if (!strcmp(w, "here")) {
        if (B.state != ST_IDLE) { out("a run is under way - bench stop first"); return; }
        cmd_here(rest);
    } else if (!strcmp(w, "stop")) {
        if (B.state == ST_IDLE) { out("no run"); return; }
        g_pendingSession = 0;
        B.goOnly = 0;
        run_finish("stopped");
        out("stopped");
    } else if (!strcmp(w, "status")) {
        static const char *names[] = { "idle", "travelling", "arriving", "warming up", "recording", "waiting to record", "starting", "looking around" };
        out("bench %s%s%s, step %d/%d, pass %d/%d, %d segments, %d skipped, %u rows%s",
            names[B.state <= ST_LOOK ? B.state : 0],
            B.state == ST_IDLE ? "" : " ", B.state == ST_IDLE ? "" : B.segName,
            B.cur + 1, B.nSteps, B.pass + 1, B.passes, B.segments, B.skipped, B.nRows,
            view_calls_ok() ? "" : "; the view cannot be set on this build");
    } else {
        out("bench help lists the commands");
    }
}
