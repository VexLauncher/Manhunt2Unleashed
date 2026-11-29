/* Manhunt 2: Reborn - native Windows x64 host.
 *
 * Standalone Win32 executable: no emulator, no external runtime. It boots a
 * PS2 ELF image into the Emotion Engine core, executes the statically
 * recompiled native blocks, presents the Graphics Synthesizer output through
 * a DIB and plays SPU2 audio through waveOut.
 *
 * The recompiled game blocks are linked into this binary through
 * ee_register_generated_blocks(); when they are absent the weak default runs
 * the reference interpreter, so the host still boots.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ee_core.h"
#include "gs.h"
#include "spu2.h"
#include "elf_loader.h"
#include "config.h"

#define APP_NAME        "Manhunt 2: Reborn"
#define TARGET_HZ       60
#define INSN_PER_FRAME  400000ULL      /* EE instruction budget per frame */
#define AUDIO_FRAMES    1024
#define AUDIO_BUFFERS   4

/* ------------------------------------------------------------------ logging */

static FILE* g_log = NULL;

static void m2r_log(const char* fmt, ...)
{
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

static void m2r_fatal(const char* fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    m2r_log("FATAL: %s", buf);
    MessageBoxA(NULL, buf, APP_NAME " - fatal error", MB_OK | MB_ICONERROR);
}

/* -------------------------------------------------------------------- input */

/* Input state published for the game's pad emulation layer. The recompiled
 * game code reads the pad through this struct rather than through SIO2. */
typedef struct M2RInput {
    /* Analog sticks, -1.0 .. 1.0 */
    float lx, ly, rx, ry;
    /* Buttons, 1 while held */
    int  forward, back, left, right;
    int  action, aim, run, crouch, inventory, pause, execute;
    /* Mouse look delta for this frame, already scaled by sensitivity. */
    float mouse_dx, mouse_dy;
} M2RInput;

static M2RInput g_input;

typedef struct Host {
    HWND      hwnd;
    HDC       hdc;
    HDC       memdc;
    HBITMAP   dib;
    u32*      pixels;        /* RGBA8888 frame produced by gs_present() */
    int       width, height;
    int       running;
    int       have_focus;

    u8        keys[256];
    float     mouse_dx, mouse_dy;

    /* waveOut audio */
    HWAVEOUT  wave;
    WAVEHDR   hdr[AUDIO_BUFFERS];
    s16*      abuf[AUDIO_BUFFERS];
    int       wave_started;
} Host;

static Host g_host;

/* XInput is loaded dynamically so the executable runs on systems without it. */
typedef struct {
    DWORD dwPacketNumber;
    struct { WORD wButtons; BYTE bLeftTrigger; BYTE bRightTrigger;
             SHORT sThumbLX; SHORT sThumbLY; SHORT sThumbRX; SHORT sThumbRY; } Gamepad;
} XI_STATE;

typedef DWORD (WINAPI *PFN_XInputGetState)(DWORD, XI_STATE*);
static PFN_XInputGetState g_xinput_get_state = NULL;

static void input_init(void)
{
    HMODULE mod = LoadLibraryA("xinput1_4.dll");
    if (!mod) mod = LoadLibraryA("xinput1_3.dll");
    if (!mod) mod = LoadLibraryA("xinput9_1_0.dll");
    if (mod) g_xinput_get_state = (PFN_XInputGetState)GetProcAddress(mod, "XInputGetState");
    m2r_log("controller: %s", g_xinput_get_state ? "XInput available" : "no XInput, keyboard/mouse only");
}

static void input_poll(const M2RConfig* cfg)
{
    int down_forward = g_host.keys[cfg->key_forward] & 0x80;
    int down_back    = g_host.keys[cfg->key_back]    & 0x80;
    int down_left    = g_host.keys[cfg->key_left]    & 0x80;
    int down_right   = g_host.keys[cfg->key_right]   & 0x80;

    g_input.forward = down_forward;
    g_input.back    = down_back;
    g_input.left    = down_left;
    g_input.right   = down_right;

    g_input.crouch    = (g_host.keys[cfg->key_crouch]    & 0x80) ? 1 : 0;
    g_input.action    = (g_host.keys[cfg->key_action]    & 0x80) ? 1 : 0;
    g_input.aim       = (g_host.keys[cfg->key_aim]       & 0x80) ? 1 : 0;
    g_input.run       = (g_host.keys[cfg->key_run]       & 0x80) ? 1 : 0;
    g_input.inventory = (g_host.keys[cfg->key_inventory] & 0x80) ? 1 : 0;
    g_input.pause     = (g_host.keys[cfg->key_pause]     & 0x80) ? 1 : 0;
    g_input.execute   = (g_host.keys[cfg->key_execute]   & 0x80) ? 1 : 0;

    /* Keyboard movement feeds the left stick when no controller is active. */
    g_input.lx = (float)((down_right ? 1 : 0) - (down_left ? 1 : 0));
    g_input.ly = (float)((down_back  ? 1 : 0) - (down_forward ? 1 : 0));

    /* Mouse look. */
    g_input.mouse_dx = g_host.mouse_dx * cfg->mouse_sensitivity;
    g_input.mouse_dy = g_host.mouse_dy * cfg->mouse_sensitivity * (cfg->invert_mouse_y ? -1.0f : 1.0f);
    g_host.mouse_dx = 0.0f;
    g_host.mouse_dy = 0.0f;

    /* Controller overrides the keyboard axes when one is connected. */
    if (cfg->controller_enabled && g_xinput_get_state) {
        XI_STATE st;
        if (g_xinput_get_state(0, &st) == 0) {
            float dz = cfg->controller_deadzone;
            float lx = (float)st.Gamepad.sThumbLX / 32767.0f;
            float ly = (float)st.Gamepad.sThumbLY / 32767.0f;
            float rx = (float)st.Gamepad.sThumbRX / 32767.0f;
            float ry = (float)st.Gamepad.sThumbRY / 32767.0f;

            if (lx > -dz && lx < dz) lx = 0.0f;
            if (ly > -dz && ly < dz) ly = 0.0f;
            if (rx > -dz && rx < dz) rx = 0.0f;
            if (ry > -dz && ry < dz) ry = 0.0f;

            if (lx != 0.0f || ly != 0.0f) { g_input.lx = lx; g_input.ly = -ly; }
            g_input.rx = rx;
            g_input.ry = ry;

            /* Standard XInput button bits. */
            if (st.Gamepad.wButtons & 0x0001) g_input.action = 1;   /* A */
            if (st.Gamepad.wButtons & 0x0002) g_input.back   = 1;   /* B */
            if (st.Gamepad.wButtons & 0x0004) g_input.crouch = 1;   /* X */
            if (st.Gamepad.wButtons & 0x0008) g_input.inventory = 1;/* Y */
            if (st.Gamepad.wButtons & 0x0100) g_input.aim    = 1;   /* LB */
            if (st.Gamepad.wButtons & 0x0200) g_input.run    = 1;   /* RB */
            if (st.Gamepad.wButtons & 0x1000) g_input.pause  = 1;   /* START */
        }
    }
}

/* -------------------------------------------------------------------- audio */

static void audio_open(const M2RConfig* cfg, SPU2* spu2)
{
    WAVEFORMATEX fmt;
    int i;

    memset(&fmt, 0, sizeof(fmt));
    fmt.wFormatTag      = WAVE_FORMAT_PCM;
    fmt.nChannels       = 2;
    fmt.nSamplesPerSec  = SPU2_SAMPLE_RATE;
    fmt.wBitsPerSample  = 16;
    fmt.nBlockAlign     = (WORD)(fmt.nChannels * fmt.wBitsPerSample / 8);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

    if (waveOutOpen(&g_host.wave, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        m2r_log("audio: waveOutOpen failed, running without sound");
        g_host.wave = NULL;
        return;
    }

    for (i = 0; i < AUDIO_BUFFERS; i++) {
        g_host.abuf[i] = (s16*)calloc(AUDIO_FRAMES * 2, sizeof(s16));
        memset(&g_host.hdr[i], 0, sizeof(WAVEHDR));
        g_host.hdr[i].lpData         = (LPSTR)g_host.abuf[i];
        g_host.hdr[i].dwBufferLength = AUDIO_FRAMES * 2 * sizeof(s16);
        waveOutPrepareHeader(g_host.wave, &g_host.hdr[i], sizeof(WAVEHDR));
    }

    if (spu2) spu2->master_volume = cfg->volume_master;

    m2r_log("audio: %d Hz stereo, %d buffers of %d frames",
            SPU2_SAMPLE_RATE, AUDIO_BUFFERS, AUDIO_FRAMES);
}

/* Called once per frame: refill any buffer the sound card has finished. */
static void audio_service(SPU2* spu2)
{
    int i;
    if (!g_host.wave || !spu2) return;

    for (i = 0; i < AUDIO_BUFFERS; i++) {
        if (!(g_host.hdr[i].dwFlags & WHDR_INQUEUE)) {
            spu2_render(spu2, g_host.abuf[i], AUDIO_FRAMES);
            g_host.hdr[i].dwFlags &= ~WHDR_DONE;
            if (waveOutWrite(g_host.wave, &g_host.hdr[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
                return;
        }
    }
    g_host.wave_started = 1;
}

static void audio_close(void)
{
    int i;
    if (!g_host.wave) return;
    waveOutReset(g_host.wave);
    for (i = 0; i < AUDIO_BUFFERS; i++) {
        waveOutUnprepareHeader(g_host.wave, &g_host.hdr[i], sizeof(WAVEHDR));
        free(g_host.abuf[i]);
        g_host.abuf[i] = NULL;
    }
    waveOutClose(g_host.wave);
    g_host.wave = NULL;
}

/* ------------------------------------------------------------------ window */

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CLOSE:
    case WM_DESTROY:
        g_host.running = 0;
        PostQuitMessage(0);
        return 0;

    case WM_SETFOCUS:
        g_host.have_focus = 1;
        return 0;

    case WM_KILLFOCUS:
        g_host.have_focus = 0;
        memset(g_host.keys, 0, sizeof(g_host.keys));
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (wp < 256) g_host.keys[wp] = 0x80;
        if (wp == VK_ESCAPE) g_host.running = 0;
        return 0;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (wp < 256) g_host.keys[wp] = 0;
        return 0;

    case WM_MOUSEMOVE:
        if (g_host.have_focus) {
            g_host.mouse_dx += (float)(short)LOWORD(lp);
            g_host.mouse_dy += (float)(short)HIWORD(lp);
        }
        return 0;

    case WM_LBUTTONDOWN: g_host.keys[VK_LBUTTON] = 0x80; return 0;
    case WM_LBUTTONUP:   g_host.keys[VK_LBUTTON] = 0;    return 0;
    case WM_RBUTTONDOWN: g_host.keys[VK_RBUTTON] = 0x80; return 0;
    case WM_RBUTTONUP:   g_host.keys[VK_RBUTTON] = 0;    return 0;

    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static int window_create(const M2RConfig* cfg)
{
    WNDCLASSEXA wc;
    BITMAPINFO bmi;
    RECT rc;
    DWORD style = WS_OVERLAPPEDWINDOW;
    int w = cfg->width, h = cfg->height;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc   = wnd_proc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "M2RRebornWindow";

    if (!RegisterClassExA(&wc)) {
        m2r_fatal("RegisterClassEx failed (%lu)", GetLastError());
        return -1;
    }

    rc.left = 0; rc.top = 0; rc.right = w; rc.bottom = h;
    AdjustWindowRect(&rc, style, FALSE);

    g_host.hwnd = CreateWindowExA(
        0, wc.lpszClassName, APP_NAME " - native recompilation",
        style, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, wc.hInstance, NULL);

    if (!g_host.hwnd) {
        m2r_fatal("CreateWindowEx failed (%lu)", GetLastError());
        return -1;
    }

    if (cfg->fullscreen) {
        SetWindowLongA(g_host.hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(g_host.hwnd, HWND_TOP, 0, 0,
                     GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                     SWP_FRAMECHANGED);
    }

    g_host.width  = w;
    g_host.height = h;
    g_host.hdc    = GetDC(g_host.hwnd);
    g_host.memdc  = CreateCompatibleDC(g_host.hdc);

    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h;          /* top-down */
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    g_host.dib = CreateDIBSection(g_host.hdc, &bmi, DIB_RGB_COLORS,
                                  (void**)&g_host.pixels, NULL, 0);
    if (!g_host.dib || !g_host.pixels) {
        m2r_fatal("CreateDIBSection failed (%lu)", GetLastError());
        return -1;
    }

    SelectObject(g_host.memdc, g_host.dib);
    ShowWindow(g_host.hwnd, SW_SHOW);
    UpdateWindow(g_host.hwnd);
    SetForegroundWindow(g_host.hwnd);

    m2r_log("window: %dx%d%s", w, h, cfg->fullscreen ? " fullscreen" : " windowed");
    return 0;
}

static void present(GS* gs)
{
    if (!gs || !g_host.pixels) return;
    gs_present(gs, g_host.pixels, g_host.width, g_host.height);
    StretchBlt(g_host.hdc, 0, 0, g_host.width, g_host.height,
               g_host.memdc, 0, 0, g_host.width, g_host.height, SRCCOPY);
}

/* -------------------------------------------------------------------- boot */

static void exe_dir(char* out, size_t n)
{
    char* slash;
    GetModuleFileNameA(NULL, out, (DWORD)n);
    slash = strrchr(out, '\\');
    if (slash) *(slash + 1) = '\0';
}

static int file_exists(const char* p)
{
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int resolve_game_elf(const char* argv1, char* out, size_t n)
{
    static const char* candidates[] = {
        "game\\SLUS_216.55", "game\\SLES_548.19", "game\\SLPM_667.10",
        "SLUS_216.55", "SLES_548.19", "game\\manhunt2.elf", "game\\main.elf"
    };
    char base[CFG_PATH_LEN];
    size_t i;

    if (argv1 && argv1[0] && file_exists(argv1)) {
        strncpy(out, argv1, n - 1); out[n - 1] = '\0';
        return 0;
    }

    exe_dir(base, sizeof(base));
    for (i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        snprintf(out, n, "%s%s", base, candidates[i]);
        if (file_exists(out)) return 0;
    }

    /* Last resort: any .elf in game\. */
    {
        char pattern[CFG_PATH_LEN + 8];
        WIN32_FIND_DATAA fd;
        HANDLE h;
        snprintf(pattern, sizeof(pattern), "%sgame\\*.elf", base);
        h = FindFirstFileA(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            snprintf(out, n, "%sgame\\%s", base, fd.cFileName);
            FindClose(h);
            return 0;
        }
    }

    return -1;
}

static int load_elf_into(EE_Core* c, const char* path, u32* entry)
{
    ElfImage img;
    int s;

    memset(&img, 0, sizeof(img));
    if (elf_load_file(&img, path) != 0) {
        m2r_fatal("Cannot load PS2 ELF:\n%s\n\n%s", path, img.error);
        return -1;
    }

    for (s = 0; s < img.segments_count; s++) {
        const ElfSegment* seg = &img.segments[s];
        u32 off;
        for (off = 0; off + 4 <= seg->filesz; off += 4) {
            u32 word = (u32)img.data[seg->offset + off]
                     | ((u32)img.data[seg->offset + off + 1] << 8)
                     | ((u32)img.data[seg->offset + off + 2] << 16)
                     | ((u32)img.data[seg->offset + off + 3] << 24);
            ee_write32(c, seg->vaddr + off, word);
        }
    }

    *entry = img.entry;
    m2r_log("elf: %s entry 0x%08X, %d segments", path, img.entry, img.segments_count);
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmdline, int show)
{
    M2RConfig cfg;
    EE_Core*  ee   = NULL;
    GS*       gs   = NULL;
    SPU2*     spu2 = NULL;
    char      cfg_path[CFG_PATH_LEN];
    char      log_path[CFG_PATH_LEN];
    char      elf_path[CFG_PATH_LEN];
    u32       entry = 0;
    LARGE_INTEGER freq, last, now;
    double    frame_accum = 0.0;
    const double frame_time = 1.0 / (double)TARGET_HZ;

    (void)inst; (void)prev; (void)show;

    exe_dir(cfg_path, sizeof(cfg_path));
    snprintf(log_path, sizeof(log_path), "%sm2r.log", cfg_path);
    g_log = fopen(log_path, "w");
    m2r_log("%s - session start", APP_NAME);

    /* Configuration lives next to the executable. */
    {
        char ini[CFG_PATH_LEN];
        snprintf(ini, sizeof(ini), "%smanhunt2reborn.ini", cfg_path);
        config_load(&cfg, ini);
        if (!file_exists(ini)) config_save(&cfg, ini);
        m2r_log("config: %s (%dx%d)", ini, cfg.width, cfg.height);
    }

    if (resolve_game_elf(cmdline && cmdline[0] ? cmdline : NULL, elf_path, sizeof(elf_path)) != 0) {
        m2r_fatal(
            "No PlayStation 2 game image found.\n\n"
            "Put your legally obtained Manhunt 2 PS2 ELF in a 'game' folder next to\n"
            "this executable (for example game\\SLUS_216.55), or pass the path on\n"
            "the command line:\n\n"
            "    Manhunt2Reborn.exe \"D:\\dump\\SLUS_216.55\"");
        if (g_log) fclose(g_log);
        return 2;
    }
    m2r_log("game: %s", elf_path);

    ee   = ee_create();
    gs   = gs_create();
    spu2 = spu2_create();
    if (!ee || !gs || !spu2) {
        m2r_fatal("Out of memory allocating the EE/GS/SPU2 cores.");
        return 3;
    }

    ee->gs   = gs;
    ee->spu2 = spu2;

    if (load_elf_into(ee, elf_path, &entry) != 0) return 4;

    /* Bind the statically recompiled blocks (interpreter fallback if none). */
    ee_register_generated_blocks(ee);
    m2r_log("blocks: %d registered", ee_block_count(ee));

    ee->pc  = entry;
    ee->npc = entry + 4;
    ee->running = 1;

    if (window_create(&cfg) != 0) return 5;

    input_init();
    audio_open(&cfg, spu2);

    g_host.running = 1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last);

    m2r_log("entering main loop");

    while (g_host.running) {
        MSG msg;
        u64 before;

        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_host.running = 0; break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_host.running) break;

        QueryPerformanceCounter(&now);
        frame_accum += (double)(now.QuadPart - last.QuadPart) / (double)freq.QuadPart;
        last = now;

        if (frame_accum < frame_time) {
            Sleep(1);
            continue;
        }
        frame_accum -= frame_time;
        if (frame_accum > 0.25) frame_accum = 0.0;   /* never spiral */

        input_poll(&cfg);

        /* Keep the window centre-cursor behaviour sane for mouse look. */
        if (g_host.have_focus) {
            RECT rc;
            POINT c;
            GetClientRect(g_host.hwnd, &rc);
            c.x = (rc.right - rc.left) / 2;
            c.y = (rc.bottom - rc.top) / 2;
            ClientToScreen(g_host.hwnd, &c);
            SetCursorPos(c.x, c.y);
        }

        before = ee->insn_count;
        if (ee->running) ee_run(ee, INSN_PER_FRAME);

        audio_service(spu2);
        present(gs);

        if (!ee->running) {
            m2r_log("game halted: pc 0x%08X exit %d", ee->pc, ee->exit_code);
            break;
        }
        if (ee->insn_count == before) {
            m2r_log("warning: no instructions executed this frame (pc 0x%08X)", ee->pc);
        }
    }

    m2r_log("shutting down: %llu instructions, %d unsupported",
            (unsigned long long)ee->insn_count, ee->unsupported_insn_count);
    if (ee->unsupported_insn_count)
        m2r_log("last unsupported: 0x%08X at 0x%08X",
                ee->last_unsupported_insn, ee->last_unsupported_pc);

    audio_close();

    if (g_host.dib) { DeleteObject(g_host.dib); }
    if (g_host.memdc) DeleteDC(g_host.memdc);
    if (g_host.hdc) ReleaseDC(g_host.hwnd, g_host.hdc);

    ee_destroy(ee);
    gs_destroy(gs);
    spu2_destroy(spu2);

    m2r_log("session end");
    if (g_log) fclose(g_log);
    return 0;
}
