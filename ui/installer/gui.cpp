// gui.cpp - the setup's pages, drawn with Direct2D and DirectWrite.
//
// Animation and threading model:
// - Everything that moves is a function of time (seconds from the performance counter), never of frame count:
//   page slides, fades and check-mark strokes are computed from the time an event happened; hover, press and the
//   progress bar's value approach their targets exponentially by the frame's elapsed time. A frame drawn with a huge
//   elapsed time settles every animation (the /shot mode uses that), so a picture for a fixed time is deterministic.
// - The UI thread only draws and handles input. The scan (payload, FAF, packs), the install and the uninstall run on
//   worker threads that post one message when they finish; the install's progress is read from atomics each frame.
// - A page change makes the new page current at once (its buttons take clicks immediately); the slide and fade of
//   the old and new page is only drawn, so no click is ever swallowed by an animation.
// - The window renders at the screen's rate (the Direct2D present waits for the vertical blank) while it is visible,
//   and sleeps in WaitMessage while it is minimised.
#include "gui.h"

#include "download.h"
#include "install.h"
#include "launcher.h"

#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shobjidl.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <thread>
#include <unordered_map>

namespace fas {

namespace {

constexpr float kW = 960, kH = 600;
constexpr UINT WM_APP_SCANNED = WM_APP + 1, WM_APP_FINISHED = WM_APP + 2, WM_APP_FAF = WM_APP + 3, WM_APP_LIST = WM_APP + 4;

// ---- Colours -----------------------------------------------------------------------------------------------------

D2D1_COLOR_F C(uint32_t rgb, float a = 1.f) {
    return D2D1::ColorF(((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a);
}
const uint32_t kBg = 0x0A0F1C, kPanel = 0x121A2B, kPanel2 = 0x18233A, kLine = 0x24324D, kAccent = 0x3DD6F5,
               kAccentHi = 0x86E9FB, kText = 0xF1F5FB, kGrey = 0x95A2BA, kDim = 0x5F6B84, kBad = 0xFF6B7A,
               kWarn = 0xF2B35B, kOnAccent = 0x05131C, kBlue = 0x3550E8;

D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

// ---- Easing ------------------------------------------------------------------------------------------------------

float Clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }
float EaseOut(float t) { t = Clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
float EaseInOut(float t) { t = Clamp01(t); return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
// Exponential approach: `tau` seconds to cover about 63 % of the way. A huge dt settles at once.
float Approach(float v, float target, double dt, float tau) {
    if (dt > 5) return target;
    float r = target + (v - target) * expf(-(float)dt / tau);
    return fabsf(r - target) < 0.001f ? target : r;
}
// A constant-speed ramp over `seconds`, for strokes that draw themselves (eased when drawn).
float Ramp(float v, float target, double dt, float seconds) {
    float step = (float)(dt / seconds);
    return v < target ? std::min(target, v + step) : std::max(target, v - step);
}

// ---- Drawing resources -------------------------------------------------------------------------------------------

enum Fmt { F_Title, F_Heading, F_Body, F_BodyBold, F_Small, F_SmallBold, F_SmallRight, F_Tiny, F_Button, F_Path,
           F_PathSmall, F_Strip, F_Percent, F_TinyWrap, F_Play, F_Count };

struct Res {
    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICImagingFactory* wic = nullptr;
    IDWriteTextFormat* fmt[F_Count] = {};
    ID2D1StrokeStyle* round = nullptr;
    ID2D1RoundedRectangleGeometry* window_shape = nullptr;
    IWICBitmapSource* photo = nullptr;  // the launcher's background: the menu film's first frame

    // (the one whose height is nearest above the window's, so that it is never drawn larger than it is)
    void LoadPhoto(const std::wstring& films, int height) {
        const int sizes[] = {1080, 1440, 2160};
        std::wstring file;
        for (int h : sizes)
            if (std::wstring f = Join(films, L"menu_" + std::to_wstring(h) + L".jpg"); IsFile(f)) { file = f; if (h >= height) break; }
        IWICBitmapDecoder* dec = nullptr;
        IWICBitmapFrameDecode* fr = nullptr;
        IWICFormatConverter* conv = nullptr;
        IWICBitmap* bmp = nullptr;
        if (file.empty() || !wic) return;
        // (decoded once into memory: a lost drawing target is made again without reading the file)
        if (SUCCEEDED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
            SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(wic->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(wic->CreateBitmapFromSource(conv, WICBitmapCacheOnLoad, &bmp)))
            photo = bmp;
        if (conv) conv->Release();
        if (fr) fr->Release();
        if (dec) dec->Release();
    }

    IDWriteTextFormat* Make(float size, DWRITE_FONT_WEIGHT w, bool wrap, bool ellipsis, DWRITE_TEXT_ALIGNMENT al = DWRITE_TEXT_ALIGNMENT_LEADING,
                            DWRITE_PARAGRAPH_ALIGNMENT pa = DWRITE_PARAGRAPH_ALIGNMENT_NEAR) {
        IDWriteTextFormat* f = nullptr;
        dw->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
        if (!f) return nullptr;
        f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        f->SetTextAlignment(al);
        f->SetParagraphAlignment(pa);
        if (ellipsis) {
            DWRITE_TRIMMING t{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            IDWriteInlineObject* sign = nullptr;
            dw->CreateEllipsisTrimmingSign(f, &sign);
            f->SetTrimming(&t, sign);
            if (sign) sign->Release();
        }
        return f;
    }

    bool Init(bool want_wic) {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, (void**)&d2d))) return false;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dw))) return false;
        if (want_wic && FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return false;
        const auto R = DWRITE_FONT_WEIGHT_REGULAR, S = DWRITE_FONT_WEIGHT_SEMI_BOLD;
        fmt[F_Title] = Make(42, S, false, false);
        fmt[F_Heading] = Make(27, S, false, true);
        fmt[F_Body] = Make(15, R, true, false);
        fmt[F_BodyBold] = Make(15, S, false, true);
        fmt[F_Small] = Make(13, R, true, false);
        fmt[F_SmallBold] = Make(12, S, false, false);
        fmt[F_SmallRight] = Make(13, R, false, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
        fmt[F_Tiny] = Make(12, R, false, false);
        fmt[F_TinyWrap] = Make(12, R, true, false);
        fmt[F_Button] = Make(14, S, false, false, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt[F_Path] = Make(14, R, false, true);
        fmt[F_PathSmall] = Make(13, R, false, true);
        fmt[F_Strip] = Make(12.5f, R, false, false);
        fmt[F_Play] = Make(23, S, false, false, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt[F_Percent] = Make(40, DWRITE_FONT_WEIGHT_LIGHT, false, false, DWRITE_TEXT_ALIGNMENT_TRAILING);
        for (auto* f : fmt) if (!f) return false;
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
        d2d->CreateStrokeStyle(sp, nullptr, 0, &round);
        d2d->CreateRoundedRectangleGeometry(D2D1::RoundedRect(D2D1::RectF(0, 0, kW, kH), 8, 8), &window_shape);
        return round && window_shape;
    }
};

const float kMarkSmall = 18;  // the mark in the title strip, in the window's units

// What one render target owns (recreated when the target is).
struct TargetRes {
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1RadialGradientBrush* glow1 = nullptr;
    ID2D1RadialGradientBrush* glow2 = nullptr;
    ID2D1LinearGradientBrush* sheen = nullptr;
    ID2D1LinearGradientBrush* shade = nullptr;  // (over the photo: dark on the left, where the words stand)
    ID2D1Bitmap* photo = nullptr;
    ID2D1Bitmap* mark[2] = {};  // the program's own icon: for the title strip, and large
    ID2D1Layer* layer[3] = {};
    // One picture of the program's first icon, `px` wide, as this target's bitmap (null when it cannot be had: the
    // mark is then drawn, see Mark).
    static ID2D1Bitmap* IconPicture(ID2D1RenderTarget* rt, int px) {
        HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, px, px, 0);
        if (!icon) return nullptr;
        ID2D1Bitmap* out = nullptr;
        ICONINFO ii{};
        if (GetIconInfo(icon, &ii)) {
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), px, -px, 1, 32, BI_RGB};
            std::vector<uint8_t> bits((size_t)px * px * 4);
            HDC dc = GetDC(nullptr);
            if (ii.hbmColor && GetDIBits(dc, ii.hbmColor, 0, (UINT)px, bits.data(), &bi, DIB_RGB_COLORS) == px) {
                for (size_t i = 0; i < bits.size(); i += 4)  // (Direct2D wants the colours times their cover)
                    for (int c = 0; c < 3; ++c) bits[i + c] = (uint8_t)((bits[i + c] * bits[i + 3] + 127) / 255);
                rt->CreateBitmap(D2D1::SizeU((UINT32)px, (UINT32)px), bits.data(), (UINT32)px * 4,
                                 D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &out);
            }
            ReleaseDC(nullptr, dc);
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
            if (ii.hbmMask) DeleteObject(ii.hbmMask);
        }
        DestroyIcon(icon);
        return out;
    }
    bool Make(ID2D1RenderTarget* rt, IWICBitmapSource* picture = nullptr) {
        if (picture && SUCCEEDED(rt->CreateBitmapFromWicBitmap(picture, nullptr, &photo))) {
            D2D1_GRADIENT_STOP g[3] = {{0.f, C(kBg, 0.90f)}, {0.55f, C(kBg, 0.55f)}, {1.f, C(kBg, 0.12f)}};
            ID2D1GradientStopCollection* gc = nullptr;
            rt->CreateGradientStopCollection(g, 3, &gc);
            if (gc) {
                rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(kW, 0)), gc, &shade);
                gc->Release();
            }
        }
        rt->CreateSolidColorBrush(C(kText), &brush);
        // (the icon's own picture nearest above the size it is drawn at: make_icon.py's sizes)
        float dx = 96, dy = 96;
        rt->GetDpi(&dx, &dy);
        const float want = kMarkSmall * dx / 96;
        const int have[] = {20, 24, 32, 40, 48, 64};
        int px = have[5];
        for (int h : have) if ((float)h >= want) { px = h; break; }
        mark[0] = IconPicture(rt, px);
        mark[1] = IconPicture(rt, 256);
        auto radial = [&](uint32_t rgb, float a, ID2D1RadialGradientBrush** out) {
            D2D1_GRADIENT_STOP s[3] = {{0.f, C(rgb, a)}, {0.45f, C(rgb, a * 0.35f)}, {1.f, C(rgb, 0)}};
            ID2D1GradientStopCollection* sc = nullptr;
            rt->CreateGradientStopCollection(s, 3, &sc);
            if (sc) {
                rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 0), 100, 100), sc, out);
                sc->Release();
            }
        };
        radial(kAccent, 0.13f, &glow1);
        radial(kBlue, 0.16f, &glow2);
        D2D1_GRADIENT_STOP s[3] = {{0.f, C(0xFFFFFF, 0)}, {0.5f, C(0xFFFFFF, 0.38f)}, {1.f, C(0xFFFFFF, 0)}};
        ID2D1GradientStopCollection* sc = nullptr;
        rt->CreateGradientStopCollection(s, 3, &sc);
        if (sc) {
            rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(100, 0)), sc, &sheen);
            sc->Release();
        }
        for (auto& l : layer) rt->CreateLayer(nullptr, &l);
        return brush && glow1 && glow2 && sheen && layer[0] && layer[1] && layer[2];
    }
    void Release() {
        if (brush) brush->Release();
        if (glow1) glow1->Release();
        if (glow2) glow2->Release();
        if (sheen) sheen->Release();
        if (shade) shade->Release();
        if (photo) photo->Release();
        for (auto& m : mark) if (m) m->Release();
        for (auto& l : layer) if (l) l->Release();
        *this = TargetRes{};
    }
};

// ---- The application's state -------------------------------------------------------------------------------------

enum class Page { None, Welcome, Checks, Options, Installing, Done, Uninstall, Home, Parts, News, Help };

enum Id {
    kIdNone = -1, kIdClose = 1, kIdInstall, kIdWhat, kIdBack, kIdContinue, kIdChooseFaf, kIdGetFaf, kIdRecheck, kIdBrowse,
    kIdDesktop, kIdStartMenu, kIdInstallNow, kIdCancel, kIdStart, kIdDoneClose, kIdRemove, kIdKeep, kIdRemoveSettings,
    kIdToOptions, kIdUninstallClose, kIdListRetry, kIdListSkip, kIdFull, kIdUltra,
    kIdWithFaf, kIdWithoutFaf, kIdChooseGame,
    kIdNavPlay = 40, kIdNavParts, kIdNavNews, kIdNavHelp, kIdPlay, kIdUpdate, kIdNewsLink, kIdNewPart, kIdCheckFiles, kIdRepair, kIdGoBack, kIdProblem, kIdProject,
    kIdOpenReplays, kIdOpenSaves, kIdOpenShots, kIdOpenSettings, kIdOpenInstall, kIdLookToggle, kIdPartFull,
    kIdAnimSteps = 60, kIdAnimUnfold, kIdAnimBar, kIdAnimDone, kIdAnimShared, kIdAnimScroll, kIdPack = 100, kIdPartDo = 400,
};

struct Anim { float hover = 0, press = 0, on = 0, value = 0; bool init = false; };

enum class Btn { Primary, Secondary, Ghost };

// The page's main button. It is not drawn with its page: it stays in its place at the bottom right while pages change
// and only its word (and colour) changes, so two buttons never cross-fade in one spot.
struct PrimarySpec {
    bool set = false;
    int id = -1;
    std::wstring label;
    Btn kind = Btn::Primary;
    bool enabled = false;
    float width = 172;
};

struct ScanResult {
    Payload payload;
    FafCheck faf;
    std::vector<PackInfo> packs;
    // The launcher's look: the installed version, the one kept before it, the installed parts and the program's notes.
    Payload here, kept;
    bool has_kept = false;
    std::wstring back_takes;         // the parts going back would take away (they need the newer version)
    std::string kept_why;
    Tidied tidied = Tidied::Nothing;
    std::vector<Choice> parts;
    std::vector<NewsEntry> news;
};

struct App {
    bool choice_waits = false;  // (the launcher) With or Without FAF was clicked while `unfinished`: written once it is not
    bool unfinished = false;  // (the launcher) what a stopped run left could not be undone yet
    GuiArgs args;
    HWND hwnd = nullptr;
    bool shot = false;
    // What the scan found.
    bool scanned = false;
    Payload payload;
    FafCheck faf;
    bool faf_busy = false;
    double faf_time = 0;
    std::vector<PackInfo> packs;           // the packs lying beside the setup, as scanned
    // The art packs to choose from (download.h Choice): the list's and the ones beside the setup, each ticked or not.
    std::vector<Choice> choices;
    std::vector<bool> on;
    PackList list;
    int list_state = 0;                    // 0 being read, 1 read, 2 could not be read, 3 none asked (/offline, no list)
    std::string list_error;
    int list_run = 0;                      // the read whose answer counts (WM_APP_LIST's wParam)
    bool list_skipped = false;             // the player went on without it (list_state 3)
    std::wstring list_from;                // where it was read from: the host only, or "the file beside the setup"
    // The Options page.
    std::wstring target;
    std::string target_problem;
    TargetState tstate;
    uint64_t free_bytes = 0;
    bool desktop = true, start_menu = true;  // (the Desktop's starts the launcher: Chris, 2026-12-22)
    std::string notice;  // a one-line note on the Options page (after a Cancel)
    bool unfolded = false;
    bool remove_settings = false;  // the uninstall page's check box (off by default)
    std::wstring log_path;         // shown on the failure page (the pictures show a made-up one)
    // The page flow.
    Page page = Page::None, prev = Page::None;
    double trans_t0 = -100;
    int dir = 1;
    // The worker.
    std::unique_ptr<Progress> prog;
    std::thread worker;
    // The helpers beside it (the first scan, FAF's check, the list's read): joined before the window's function returns,
    // so that none of them still runs (or logs) while the program ends. The list's read stops at a close (AbortNet).
    std::thread scan_thread, faf_thread, list_thread;
    std::shared_ptr<std::atomic<bool>> list_cancel = std::make_shared<std::atomic<bool>>(false);
    bool running = false, close_after = false, shutdown = false;  // (shutdown: Windows was asked to wait for this run)
    bool have_result = false;
    InstallResult result;
    UninstallResult uresult;
    bool uninstall_done = false;
    bool in_install = false;  // the uninstaller runs from the folder it removes: its own file stays there
    double speed = 0, speed_t = 0;
    bool speed_dl = false;  // the speed is the downloads' (else the install's)
    uint64_t speed_bytes = 0;
    std::string start_problem;
    // The shot mode's stand-ins for a running install.
    bool fake_progress = false;
    uint64_t fake_done = 0, fake_total = 0;
    int fake_phase = 1;
    std::string fake_item;
    int fake_source = 0;
    int fake_dl_index = -1, fake_dl_state = 0;
    bool fake_rebuilding = false;
    uint64_t fake_payload_kept = 0, fake_placed = 0, fake_to_place = 0;
    // The done page's list of what was installed: its first row shown (from the top), the wheel scrolls it.
    int done_first = 0;
    D2D1_RECT_F done_view{};
    uint64_t fake_dl_done = 0, fake_dl_total = 0, fake_dl_pack_done = 0, fake_dl_pack_total = 0;
    // The packs of the install that runs (or ran), in its order: the Installing and Done pages list them.
    std::vector<Choice> chosen;
    // The pack list's scroll (more than four packs), in page units; the drawn value eases to it.
    float pack_scroll = 0;
    D2D1_RECT_F pack_view{};
    // The shared main button of the old and of the current page.
    PrimarySpec prim_old, prim_cur;
    // Paths shortened in the middle, by text and width (measuring is the costly part).
    std::unordered_map<std::wstring, std::wstring> fit_cache;
    // The launcher (launcher_pages.h).
    Payload here, kept;
    bool has_kept = false;
    std::wstring back_takes;         // the parts going back would take away (they need the newer version)
    std::string kept_why;
    std::vector<NewsEntry> news;
    Offer offer;
    std::string said;              // a line about what was just done, or why something was not
    bool said_bad = false;
    Damage damage;
    bool damage_known = false, look_on = true;
    int sure = kIdNone;            // the button that waits for its second click
    float part_scroll = 0, news_scroll = 0, news_most = 0;
    std::unordered_map<std::wstring, float> news_h;
    HANDLE game = nullptr;         // the game just started: the launcher goes once its window shows
    DWORD game_pid = 0;
    double game_t0 = 0;
    // The run under way in the launcher's words: its title, the line below it, what to say when it is done, the page to
    // go back to; whether the program comes from the list's setup.
    std::wstring job, job_sub;
    std::string job_done;
    Page job_page = Page::Home;
    bool core_run = false, checking = false;
    // Input and animation.
    std::unordered_map<int, Anim> anims;
    int hover = kIdNone, press = kIdNone;
    std::vector<std::pair<int, D2D1_RECT_F>> hits;
    double now = 0, dt = 0;

    // The two switches under the pack list ("fapack 2"): the full textures (every hd pack of the chosen or installed
    // base packs) and the 8k ground (the ultra pack). The hd and ultra packs are not rows of the list.
    bool full_textures = false, ultra_ground = false;
    bool Switched(size_t i) const { return choices[i].group == "hd" || choices[i].group == "ultra"; }
    int IndexOf(const std::string& name) const {
        for (size_t k = 0; k < choices.size(); ++k) if (choices[k].name == name) return (int)k;
        return -1;
    }
    // For each choice, the index of a ticked pack that needs it (its "requires", followed through), or -1. A switched
    // ultra pack's needs count as a ticked pack's (an hd pack completes its base, chosen or installed: not marked).
    std::vector<int> NeededBy() const {
        std::vector<int> nb(choices.size(), -1);
        std::function<void(size_t, int)> mark = [&](size_t i, int by) {
            for (auto& r : choices[i].needs)
                for (size_t k = 0; k < choices.size(); ++k)
                    if (choices[k].listed && choices[k].name == r && nb[k] < 0 && !(k < on.size() && on[k]) && !Switched(k) &&
                        choices[k].state != Choice::Installed) { nb[k] = by; mark(k, by); }
        };
        for (size_t i = 0; i < choices.size(); ++i)
            if ((i < on.size() && on[i] && !Switched(i)) || (choices[i].group == "ultra" && ultra_ground && !choices[i].absent)) mark(i, (int)i);
        return nb;
    }
    bool Usable(size_t i) const { return !choices[i].old_hd && !choices[i].absent && (choices[i].listed || (choices[i].beside && choices[i].disk.ok)); }
    // Whether a row's pack goes into this run: ticked, or needed by a ticked one; never one installed already.
    bool ChosenRow(size_t i, const std::vector<int>& nb) const {
        return Usable(i) && ((i < on.size() && on[i]) || nb[i] >= 0) && choices[i].state != Choice::Installed;
    }
    // An hd pack whose base is in this run, or installed here: what the Full switch would bring.
    bool HdOffered(size_t i, const std::vector<int>& nb) const {
        const Choice& c = choices[i];
        int b = IndexOf(c.base);
        if (c.group != "hd" || !Usable(i) || b < 0) return false;
        bool base_in = ChosenRow((size_t)b, nb), base_there = choices[b].state != Choice::New;
        return (base_in || base_there) && (c.state != Choice::Installed || base_in);
    }
    bool Chosen(size_t i, const std::vector<int>& nb) const {
        const Choice& c = choices[i];
        if (c.group == "hd") return full_textures && HdOffered(i, nb);
        if (c.group == "ultra") return ultra_ground && Usable(i) && c.state != Choice::Installed;
        return ChosenRow(i, nb);
    }
    // The rows of the list: every pack that is not an hd or ultra pack.
    std::vector<size_t> Rows() const {
        std::vector<size_t> r;
        for (size_t i = 0; i < choices.size(); ++i) if (!Switched(i)) r.push_back(i);
        return r;
    }
    bool HasHd() const { for (auto& c : choices) if (c.group == "hd" && !c.old_hd && !c.absent) return true; return false; }
    bool HasUltra() const { for (auto& c : choices) if (c.group == "ultra" && !c.absent) return true; return false; }
    // (a listed pack whose bytes all lie beside the setup is not a download: its file, or all its parts, are there)
    bool Downloads(const Choice& c) const { return c.listed && !c.FromBeside(); }
    uint64_t NeedBytes() const {
        uint64_t n = payload.present ? payload.bytes : 0;
        std::vector<int> nb = NeededBy();
        for (size_t i = 0; i < choices.size(); ++i)
            if (Chosen(i, nb)) n += choices[i].Writes(full_textures) + (Downloads(choices[i]) ? choices[i].Fetches(full_textures) : 0);
        return n;
    }
    // What this run downloads (the switches as they are).
    uint64_t DownloadBytes() const { return DownloadBytes(full_textures); }
    uint64_t DownloadBytes(bool full) const {
        uint64_t n = 0;
        std::vector<int> nb = NeededBy();
        for (size_t i = 0; i < choices.size(); ++i)
            if (Chosen(i, nb) && Downloads(choices[i])) n += choices[i].Fetches(full || choices[i].group == "hd");
        return n;
    }
    // What a switch adds: the downloads and installed bytes of the hd (or ultra) packs it would bring.
    void SwitchBytes(bool hd, uint64_t& download, uint64_t& installed, size_t& packs) const {
        download = installed = 0;
        packs = 0;
        std::vector<int> nb = NeededBy();
        for (size_t i = 0; i < choices.size(); ++i) {
            const Choice& c = choices[i];
            bool offered = hd ? HdOffered(i, nb) : (c.group == "ultra" && Usable(i) && c.state != Choice::Installed);
            if (!offered) continue;
            ++packs;
            download += Downloads(c) ? c.download_bytes : 0;
            installed += c.installed_bytes;
        }
    }
    // The base packs (chosen or installed here) that are standard now and stay so unless the switch is on.
    bool InstallIsStandard() const {
        for (auto& c : choices) if (c.group.empty() && c.textures == "standard") return true;
        return false;
    }
    bool Fits() const { return free_bytes >= NeedBytes() + (16u << 20); }
    // (not while the list is read: nothing of it is ticked yet; "Go on without art" ends the wait)
    bool CanInstall() const { return list_state != 0 && target_problem.empty() && Fits() && !faf_busy && faf.AllOk() && payload.problem.empty(); }
};

int PageIndex(Page p) {
    switch (p) {
        case Page::Home: return 0;
        case Page::Parts: return 1;
        case Page::News: return 2;
        case Page::Help: return 3;
        case Page::Welcome: return 0;
        case Page::Checks: return 1;
        case Page::Options: return 2;
        case Page::Installing: return 3;
        case Page::Done: return 4;
        default: return 0;
    }
}

void Go(App& a, Page p) {
    if (p == a.page) return;
    a.prev = a.page;
    a.page = p;
    a.trans_t0 = a.now;
    a.dir = PageIndex(p) >= PageIndex(a.prev) ? 1 : -1;
}

void SetTarget(App& a, const std::wstring& t) {
    a.target = FullPath(t);
    a.target_problem = CheckTarget(a.target, a.faf);
    a.tstate = LookAtTarget(a.target);
    a.free_bytes = FreeBytes(a.target);
    // (what is to download and what is installed already depend on the folder)
    if (!a.shot && !a.args.launcher && !a.choices.empty()) RefreshChoices(a.choices, Parent(ExePath()), a.target);
}

// ---- The drawing context -----------------------------------------------------------------------------------------

struct Draw {
    ID2D1RenderTarget* rt;
    TargetRes* tr;
    Res* res;
    App* app;
    bool record = false;  // the page being drawn is the current one: its widgets take clicks

    ID2D1SolidColorBrush* B(D2D1_COLOR_F c) { tr->brush->SetColor(c); return tr->brush; }
    void Fill(D2D1_RECT_F r, float rad, D2D1_COLOR_F c) { rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), B(c)); }
    void Stroke(D2D1_RECT_F r, float rad, D2D1_COLOR_F c, float w = 1) { rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), B(c), w); }
    void Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float w) { rt->DrawLine(D2D1::Point2F(x0, y0), D2D1::Point2F(x1, y1), B(c), w, res->round); }
    void Circle(float x, float y, float r, D2D1_COLOR_F c) { rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), B(c)); }
    void Ring(float x, float y, float r, D2D1_COLOR_F c, float w) { rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), B(c), w); }
    void Text(const std::wstring& s, D2D1_RECT_F r, Fmt f, D2D1_COLOR_F c) {
        rt->DrawText(s.c_str(), (UINT32)s.size(), res->fmt[f], r, B(c), D2D1_DRAW_TEXT_OPTIONS_NONE, DWRITE_MEASURING_MODE_NATURAL);
    }
    float Width(const std::wstring& s, Fmt f) {
        IDWriteTextLayout* l = nullptr;
        res->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), res->fmt[f], 4000, 200, &l);
        if (!l) return 0;
        DWRITE_TEXT_METRICS m{};
        l->GetMetrics(&m);
        l->Release();
        return m.widthIncludingTrailingWhitespace;
    }
    float Height(const std::wstring& s, Fmt f, float width) {
        IDWriteTextLayout* l = nullptr;
        res->dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), res->fmt[f], width, 2000, &l);
        if (!l) return 0;
        DWRITE_TEXT_METRICS m{};
        l->GetMetrics(&m);
        l->Release();
        return m.height;
    }
    // An arc from angle a0 over `sweep` radians, for spinners and the background rings.
    void Arc(float cx, float cy, float r, float a0, float sweep, D2D1_COLOR_F c, float w) {
        ID2D1PathGeometry* g = nullptr;
        if (FAILED(res->d2d->CreatePathGeometry(&g))) return;
        ID2D1GeometrySink* s = nullptr;
        g->Open(&s);
        s->BeginFigure(D2D1::Point2F(cx + r * cosf(a0), cy + r * sinf(a0)), D2D1_FIGURE_BEGIN_HOLLOW);
        float a1 = a0 + sweep;
        s->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx + r * cosf(a1), cy + r * sinf(a1)), D2D1::SizeF(r, r), 0,
                                   D2D1_SWEEP_DIRECTION_CLOCKWISE, sweep > 3.14159f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
        s->EndFigure(D2D1_FIGURE_END_OPEN);
        s->Close();
        s->Release();
        rt->DrawGeometry(g, B(c), w, res->round);
        g->Release();
    }
    // A polyline drawn up to the fraction t of its length: check marks and crosses draw themselves this way.
    void Partial(const D2D1_POINT_2F* p, int n, float t, D2D1_COLOR_F c, float w) {
        float total = 0;
        for (int i = 1; i < n; ++i) total += hypotf(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
        float left = Clamp01(t) * total;
        for (int i = 1; i < n && left > 0; ++i) {
            float len = hypotf(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
            float k = std::min(1.f, left / len);
            Line(p[i - 1].x, p[i - 1].y, p[i - 1].x + (p[i].x - p[i - 1].x) * k, p[i - 1].y + (p[i].y - p[i - 1].y) * k, c, w);
            left -= len;
        }
    }
    void Tick(float cx, float cy, float s, float t, D2D1_COLOR_F c, float w) {
        D2D1_POINT_2F p[3] = {{cx - 0.30f * s, cy + 0.02f * s}, {cx - 0.08f * s, cy + 0.24f * s}, {cx + 0.32f * s, cy - 0.22f * s}};
        Partial(p, 3, EaseInOut(t), c, w);
    }
    void Cross(float cx, float cy, float s, float t, D2D1_COLOR_F c, float w) {
        float k = 0.22f * s;
        D2D1_POINT_2F a[2] = {{cx - k, cy - k}, {cx + k, cy + k}}, b[2] = {{cx + k, cy - k}, {cx - k, cy + k}};
        Partial(a, 2, EaseOut(t * 2), c, w);
        Partial(b, 2, EaseOut(t * 2 - 1), c, w);
    }
    Anim& A(int id) { return app->anims[id]; }
    // A widget takes clicks only where it can be seen: inside the clip of a scrolled list, when one is set.
    bool clipping = false;
    D2D1_RECT_F clip{};
    void Hit(int id, D2D1_RECT_F r) {
        if (!record) return;
        if (clipping) {
            r = D2D1::RectF(std::max(r.left, clip.left), std::max(r.top, clip.top), std::min(r.right, clip.right), std::min(r.bottom, clip.bottom));
            if (r.right <= r.left || r.bottom <= r.top) return;
        }
        app->hits.push_back({id, r});
    }
};

// ---- Widgets -----------------------------------------------------------------------------------------------------

// A button's colours for its kind, how far the pointer is on it and how enabled it is.
struct Look { D2D1_COLOR_F fill, text, edge, glow; };

Look ButtonLook(Btn kind, float hover, float on) {
    Look l{};
    if (kind == Btn::Primary) {
        l.fill = Mix(C(kPanel2), Mix(C(kAccent), C(kAccentHi), hover * 0.55f), on);
        l.text = Mix(C(kDim), C(kOnAccent), on);
        l.edge = C(kAccent, 0);
        l.glow = C(kAccent, 0.10f * hover * on);  // a soft glow under it while the pointer is on it
    } else if (kind == Btn::Secondary) {
        l.fill = Mix(C(kPanel), C(kPanel2), 0.4f + 0.6f * hover);
        l.text = Mix(C(kDim), C(kText), on);
        l.edge = Mix(C(kLine), C(kAccent, 0.7f), hover * 0.6f);
        l.glow = C(kAccent, 0);
    } else {
        l.fill = C(kPanel2, 0.8f * hover);
        l.text = Mix(C(kDim), Mix(C(kGrey), C(kText), hover), on);
        l.edge = C(kLine, 0);
        l.glow = C(kAccent, 0);
    }
    return l;
}

Look MixLook(const Look& a, const Look& b, float t) {
    return {Mix(a.fill, b.fill, t), Mix(a.text, b.text, t), Mix(a.edge, b.edge, t), Mix(a.glow, b.glow, t)};
}

// The body of a button (glow, fill, edge), lifted slightly on hover and pressed inward, about its centre; returns the
// rectangle drawn.
D2D1_RECT_F ButtonBody(Draw& d, D2D1_RECT_F r, float hover, float press, const Look& l, float alpha = 1) {
    float s = 1.f + 0.018f * hover - 0.035f * press;
    float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, hw = (r.right - r.left) / 2 * s, hh = (r.bottom - r.top) / 2 * s;
    D2D1_RECT_F q = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
    auto A = [&](D2D1_COLOR_F c) { c.a *= alpha; return c; };
    if (l.glow.a > 0.001f) d.Fill(D2D1::RectF(q.left - 4, q.top - 2, q.right + 4, q.bottom + 6), 12, A(l.glow));
    d.Fill(q, 8, A(l.fill));
    if (l.edge.a > 0.001f) d.Stroke(D2D1::RectF(q.left + 0.5f, q.top + 0.5f, q.right - 0.5f, q.bottom - 0.5f), 7.5f, A(l.edge), 1);
    return q;
}

void Button(Draw& d, int id, D2D1_RECT_F r, const std::wstring& label, Btn kind, bool enabled = true) {
    App& a = *d.app;
    Anim& an = d.A(id);
    bool hov = enabled && d.record && a.hover == id;
    bool prs = hov && a.press == id;
    if (!an.init) { an.on = enabled ? 1.f : 0.f; an.init = true; }
    an.hover = Approach(an.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    an.press = Approach(an.press, prs ? 1.f : 0.f, a.dt, 0.025f);
    an.on = Approach(an.on, enabled ? 1.f : 0.f, a.dt, 0.08f);
    if (enabled) d.Hit(id, r);
    Look l = ButtonLook(kind, an.hover, an.on);
    D2D1_RECT_F q = ButtonBody(d, r, an.hover, an.press, l);
    d.Text(label, q, F_Button, l.text);
}

// A page names its main button; the frame draws it (SharedPrimary).
void Primary(Draw& d, int id, const std::wstring& label, Btn kind, bool enabled, float width = 172) {
    PrimarySpec& s = d.record ? d.app->prim_cur : d.app->prim_old;
    s.set = true;
    s.id = id;
    s.label = label;
    s.kind = kind;
    s.enabled = enabled;
    s.width = width;
}

// A check box with its label; the mark draws itself when it turns on.
void CheckBox(Draw& d, int id, float x, float y, const std::wstring& label, bool on, bool enabled = true) {
    App& a = *d.app;
    Anim& an = d.A(id);
    if (!an.init) { an.on = on ? 1.f : 0.f; an.init = true; }
    bool hov = enabled && d.record && a.hover == id;
    an.hover = Approach(an.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    an.press = Approach(an.press, hov && a.press == id ? 1.f : 0.f, a.dt, 0.025f);
    an.on = Ramp(an.on, on ? 1.f : 0.f, a.dt, 0.16f);
    float w = d.Width(label, F_Body);
    D2D1_RECT_F hit = D2D1::RectF(x - 4, y - 6, x + 30 + w, y + 24);
    if (enabled) d.Hit(id, hit);
    float s = 1.f - 0.08f * an.press;
    float c = 9, cx = x + c, cy = y + c;
    D2D1_RECT_F box = D2D1::RectF(cx - c * s, cy - c * s, cx + c * s, cy + c * s);
    float fill = EaseOut(an.on);
    d.Fill(box, 5, Mix(C(kPanel2), C(kAccent), fill));
    d.Stroke(box, 5, Mix(Mix(C(kLine), C(kAccent, 0.8f), an.hover), C(kAccent), fill), 1.2f);
    if (an.on > 0) d.Tick(cx, cy + 0.5f, 15, an.on, C(kOnAccent), 2.2f);
    d.Text(label, D2D1::RectF(x + 28, y - 1, x + 30 + w + 4, y + 22), F_Body, enabled ? Mix(C(kGrey), C(kText), 0.75f + 0.25f * an.hover) : C(kDim));
}

// The setup's mark: the program's own icon; without it a ring with a rising chevron.
// A dimmed mark is drawn in opaque colours mixed toward the background: the chevron's two strokes overlap at the
// tip, and translucent strokes would show the overlap as a darker seam.
void Mark(Draw& d, float cx, float cy, float s, float alpha = 1) {
    if (ID2D1Bitmap* own = d.tr->mark[s > kMarkSmall ? 1 : 0]) {
        d.rt->DrawBitmap(own, D2D1::RectF(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2), alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        return;
    }
    d.Ring(cx, cy, s * 0.42f, Mix(C(kBg), C(kAccent), alpha), s * 0.09f);
    D2D1_POINT_2F p[3] = {{cx - s * 0.20f, cy + s * 0.10f}, {cx, cy - s * 0.11f}, {cx + s * 0.20f, cy + s * 0.10f}};
    d.Partial(p, 3, 1, Mix(C(kBg), C(kText), alpha), s * 0.09f);
}

// A status dot for a check: a spinner while waiting, then a tick or a cross that draws itself.
void Status(Draw& d, float cx, float cy, int state /*0 wait, 1 ok, 2 bad*/, float t) {
    if (state == 0) {
        d.Ring(cx, cy, 12, C(kLine), 2);
        d.Arc(cx, cy, 12, (float)fmod(d.app->now * 5.0, 6.2831853), 1.6f, C(kAccent), 2.2f);
        return;
    }
    D2D1_COLOR_F c = state == 1 ? C(kAccent) : C(kBad);
    float k = EaseOut(t * 1.6f);
    d.Circle(cx, cy, 13 * (0.7f + 0.3f * k), Mix(C(kBg, 0), Mix(c, C(kBg), 0.82f), k));
    d.Ring(cx, cy, 13 * (0.7f + 0.3f * k), Mix(C(kLine, 0), c, k), 1.6f);
    float m = Clamp01((t - 0.25f) / 0.75f);
    if (state == 1) d.Tick(cx, cy, 22, m, c, 2.4f);
    else d.Cross(cx, cy, 22, m, c, 2.4f);
}

// ---- The window's frame: background, title strip, steps ----------------------------------------------------------

const float kL = 64, kR = 896, kBtnY = 534, kBtnH = 42;

void Background(Draw& d) {
    double t = d.app->now;
    if (d.tr->photo) {
        // The launcher: the menu's film as a still, filling the window and drifting slowly; darker behind the other pages.
        const D2D1_SIZE_F s = d.tr->photo->GetSize();
        const float k = std::max(kW / s.width, kH / s.height) * 1.05f, w = s.width * k, h = s.height * k;
        const float x = (kW - w) / 2 * (1 + 0.8f * (float)sin(t * 0.045)), y = (kH - h) / 2 * (1 + 0.8f * (float)cos(t * 0.037));
        Anim& dim = d.A(kIdAnimShared + 1000);
        const float to = d.app->page == Page::Home ? 0.f : 0.80f;
        if (!dim.init) dim.value = to, dim.init = true;
        dim.value = Approach(dim.value, to, d.app->dt, 0.09f);
        d.rt->DrawBitmap(d.tr->photo, D2D1::RectF(x, y, x + w, y + h), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        if (d.tr->shade) d.rt->FillRectangle(D2D1::RectF(0, 0, kW, kH), d.tr->shade);
        d.rt->FillRectangle(D2D1::RectF(0, 0, kW, kH), d.B(C(kBg, dim.value)));
        d.rt->FillRectangle(D2D1::RectF(0, 0, kW, 40), d.B(C(kBg, 0.55f)));
        d.rt->FillRectangle(D2D1::RectF(0, kBtnY - 14, kW, kH), d.B(C(kBg, 0.62f)));
        return;
    }
    d.rt->FillRectangle(D2D1::RectF(0, 0, kW, kH), d.B(C(kBg)));
    // Two soft lights drifting slowly on long, unequal periods: alive, never busy.
    float x1 = 210 + 70 * (float)sin(t * 0.071), y1 = 110 + 50 * (float)cos(t * 0.053);
    float x2 = 800 + 60 * (float)cos(t * 0.061), y2 = 520 + 40 * (float)sin(t * 0.083);
    d.tr->glow1->SetCenter(D2D1::Point2F(x1, y1));
    d.tr->glow1->SetRadiusX(560);
    d.tr->glow1->SetRadiusY(420);
    d.rt->FillRectangle(D2D1::RectF(0, 0, kW, kH), d.tr->glow1);
    d.tr->glow2->SetCenter(D2D1::Point2F(x2, y2));
    d.tr->glow2->SetRadiusX(520);
    d.tr->glow2->SetRadiusY(380);
    d.rt->FillRectangle(D2D1::RectF(0, 0, kW, kH), d.tr->glow2);
    // Two faint rings on the right with short arcs turning slowly in opposite directions.
    float cx = 760, cy = 300;
    d.Ring(cx, cy, 232, C(0xFFFFFF, 0.035f), 1);
    d.Ring(cx, cy, 176, C(0xFFFFFF, 0.025f), 1);
    d.Arc(cx, cy, 232, (float)fmod(t * 0.10, 6.2831853), 1.1f, C(kAccent, 0.16f), 1.6f);
    d.Arc(cx, cy, 176, (float)fmod(-t * 0.07 + 2.0, 6.2831853), 0.7f, C(kAccentHi, 0.10f), 1.4f);
}

void TitleStrip(Draw& d) {
    App& a = *d.app;
    Mark(d, 26, 21, kMarkSmall);
    d.Text(a.args.uninstall ? L"FA Remastered - Uninstall" : a.args.launcher ? L"FA Remastered" : L"FA Remastered Setup", D2D1::RectF(44, 12, 400, 32), F_Strip, C(kGrey));
    D2D1_RECT_F r = D2D1::RectF(kW - 48, 0, kW, 40);
    Anim& an = d.A(kIdClose);
    bool hov = a.hover == kIdClose;
    an.hover = Approach(an.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    an.press = Approach(an.press, hov && a.press == kIdClose ? 1.f : 0.f, a.dt, 0.025f);
    a.hits.push_back({kIdClose, r});
    if (an.hover > 0) d.rt->FillRectangle(r, d.B(C(0xE5484D, 0.85f * an.hover)));
    float cx = kW - 24, cy = 20, k = 5.f * (1 - 0.12f * an.press);
    D2D1_COLOR_F c = Mix(C(kGrey), C(0xFFFFFF), an.hover);
    d.Line(cx - k, cy - k, cx + k, cy + k, c, 1.3f);
    d.Line(cx + k, cy - k, cx - k, cy + k, c, 1.3f);
}

void Steps(Draw& d) {
    App& a = *d.app;
    static const wchar_t* names[] = {L"Welcome", L"Checks", L"Options", L"Installing", L"Done"};
    int i = PageIndex(a.page);
    Anim& an = d.A(kIdAnimSteps);
    if (!an.init) { an.value = (float)i; an.init = true; }
    an.value = Approach(an.value, (float)i, a.dt, 0.07f);
    float x0 = 64, y = 556;
    for (int k = 0; k < 5; ++k) d.Circle(x0 + k * 16, y, 2.6f, k <= i ? C(kAccent, 0.55f) : C(kLine));
    float px = x0 + an.value * 16;
    d.Fill(D2D1::RectF(px - 7, y - 3, px + 7, y + 3), 3, C(kAccent));
    d.Text(names[i], D2D1::RectF(x0 + 5 * 16 + 6, y - 9, x0 + 300, y + 10), F_Tiny, C(kGrey));
}

// ---- The pages ---------------------------------------------------------------------------------------------------

const float kPackTop = 260, kPackRow = 44, kPackRows = 4;  // the pack list: four rows show, more scroll

D2D1_RECT_F PrimaryRect(float w = 172) { return D2D1::RectF(kR - w, kBtnY, kR, kBtnY + kBtnH); }
D2D1_RECT_F SecondaryRect(float right_of_primary_w = 172, float w = 120) {
    float r = kR - right_of_primary_w - 12;
    return D2D1::RectF(r - w, kBtnY, r, kBtnY + kBtnH);
}

// A path that does not fit is cut in the middle: the drive (or first part) and the last folders stay readable,
// "C:\Users\...\Programs\FA Remastered". Text without a separator is left to the format's end ellipsis.
std::wstring FitPath(Draw& d, const std::wstring& s, Fmt f, float width) {
    if (s.empty() || width <= 0) return s;
    std::wstring key = s + L"|" + std::to_wstring((int)width) + L"|" + std::to_wstring((int)f);
    auto& cache = d.app->fit_cache;
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    std::wstring out = s;
    if (d.Width(s, f) > width) {
        wchar_t sep = s.find(L'\\') != std::wstring::npos ? L'\\' : L'/';
        std::vector<std::wstring> parts;
        size_t p = 0;
        while (p <= s.size()) {
            size_t e = s.find(sep, p);
            if (e == std::wstring::npos) e = s.size();
            parts.push_back(s.substr(p, e - p));
            p = e + 1;
        }
        // (a UNC path's leading empty parts and server name stay with the head)
        size_t h = 0;
        while (h + 1 < parts.size() && parts[h].empty()) ++h;
        std::wstring head;
        for (size_t k = 0; k <= h; ++k) head += parts[k] + sep;
        if (parts.size() > h + 2) {
            out = head + L"\u2026" + sep + parts.back();
            for (size_t k = h + 2; k + 1 < parts.size(); ++k) {
                std::wstring tail;
                for (size_t m = k; m < parts.size(); ++m) tail += (m > k ? std::wstring(1, sep) : L"") + parts[m];
                std::wstring c = head + L"\u2026" + sep + tail;
                if (d.Width(c, f) <= width) { out = c; break; }
            }
        }
    }
    if (cache.size() > 512) cache.clear();
    cache[key] = out;
    return out;
}

// A line of text whose middle part is a path: the path is shortened to what is left of the width.
void PathLine(Draw& d, const std::wstring& before, const std::wstring& path, const std::wstring& after, D2D1_RECT_F r, Fmt f, D2D1_COLOR_F c) {
    float room = (r.right - r.left) - d.Width(before, f) - d.Width(after, f) - 2;
    d.Text(before + FitPath(d, path, f, room) + after, r, f, c);
}

// A small status for a list line: a ring while waiting, a turning arc while running, a tick that draws itself when done.
void MiniStatus(Draw& d, float cx, float cy, int state, float t) {
    if (state == 0) { d.Ring(cx, cy, 7.5f, C(kLine), 1.4f); return; }
    if (state == 1) {
        d.Ring(cx, cy, 7.5f, C(kLine), 1.4f);
        d.Arc(cx, cy, 7.5f, (float)fmod(d.app->now * 5.0, 6.2831853), 1.7f, C(kAccent), 1.8f);
        return;
    }
    float k = EaseOut(t * 1.6f);
    d.Circle(cx, cy, 8.5f, Mix(C(kBg, 0), Mix(C(kAccent), C(kBg), 0.8f), k));
    d.Tick(cx, cy, 15, Clamp01((t - 0.2f) / 0.8f), C(kAccent), 2.f);
}

// The lines of what an install writes: the program, then each chosen pack, each with its state (0 waiting, 1 running,
// 2 done) and, on the right, its size or what is happening to it now (downloading, checking, installing).
struct ListRow { std::wstring name, kind, size; int state; bool busy_text = false; };

std::wstring TimeLeft(double seconds) {
    if (seconds < 60) return L"about " + std::to_wstring((int)ceil(std::max(1.0, seconds))) + L" s left";
    return L"about " + std::to_wstring((int)ceil(seconds / 60)) + L" min left";
}

// The word for a pack's kind: the pack's own label when it has one ("Shared"), else the kind's word.
// The parts of a run, each with the size of what this run does to it (its full textures come along, or do not).
void SettleSizes(std::vector<Choice>& chosen) {
    for (auto& c : chosen) {
        const bool full = std::any_of(chosen.begin(), chosen.end(), [&](const Choice& h) { return h.group == "hd" && h.base == c.name; });
        if (c.group.empty() && !c.AsListed(full)) c.by_pieces = false, c.download_bytes = c.whole_bytes, c.writes = c.installed_bytes;
    }
}

std::wstring KindTag(const Choice& c) { return c.label.empty() ? KindWords(c.kind) : Widen(c.label); }

std::vector<ListRow> InstallRows(App& a, bool finished) {
    const bool fake = a.fake_progress;
    int cur = fake ? a.fake_source : a.prog ? a.prog->source.load() : -2;
    int phase = fake ? a.fake_phase : a.prog ? a.prog->phase.load() : 0;
    int dli = fake ? a.fake_dl_index : a.prog ? a.prog->dl_index.load() : -1;
    int dls = fake ? a.fake_dl_state : a.prog ? a.prog->dl_state.load() : 0;
    uint64_t pd = fake ? a.fake_dl_pack_done : a.prog ? a.prog->dl_pack_done.load() : 0;
    uint64_t pt = fake ? a.fake_dl_pack_total : a.prog ? a.prog->dl_pack_total.load() : 0;
    const bool downloading = !finished && (dls == 1 || dls == 2), look = !fake && a.prog && a.prog->look_total.load();
    auto install_state = [&](int idx) { return finished || (phase >= 2 && phase != 4) || cur > idx ? 2 : cur == idx && phase == 1 ? 1 : 0; };
    std::vector<ListRow> rows;
    if (a.payload.present) {
        ListRow r{L"FA Remastered", L"the program", HumanBytesW(a.payload.bytes) + L" · " + Grouped(a.payload.count) + L" files", install_state(-1)};
        // (the program's files already in place byte for byte are kept: an "Add full textures" run leaves the program as
        // it is, and says so)
        uint64_t kept = fake ? a.fake_payload_kept : a.prog ? a.prog->payload_kept.load() : 0;
        if (finished && !fake && a.have_result) kept = a.result.payload_kept;
        if (a.core_run && !finished) r.size = HumanBytesW(a.payload.bytes) + L" to download";
        if (a.core_run && downloading) {
            // (the launcher's update: the program is fetched first)
            r.state = dli == -2 ? 1 : 0;
            r.busy_text = dli == -2;
            r.size = dli != -2 ? L"downloaded" : dls == 2 || !pt ? L"looking at what has changed" : HumanBytesW(pd) + L" of " + HumanBytesW(pt);
        }
        else if (a.core_run && !finished && r.state) r.size = L"installing", r.busy_text = r.state == 1;
        else if (downloading) { r.state = 0; r.size = L"after the downloads"; }
        else if (kept && kept >= a.payload.count) { r.state = phase >= 1 || finished ? 2 : r.state; r.size = L"kept · unchanged"; }
        else if (kept && r.state == 2) r.size = Grouped(a.payload.count - kept) + L" files written · " + Grouped(kept) + L" unchanged";
        rows.push_back(r);
    }
    for (size_t i = 0; i < a.chosen.size(); ++i) {
        const Choice& c = a.chosen[i];
        const bool dl = a.Downloads(c);
        std::wstring kind = c.group == "hd" ? L"Full textures" : c.group == "ultra" ? L"Ultra ground" : KindTag(c);
        // (where its bytes come from, while it waits: beside the setup, the parts of an earlier run, or the net)
        ListRow r{c.title, kind,
                  c.FromBeside() ? L"from beside the setup"
                  : !dl          ? L"on disk · " + HumanBytesW(c.installed_bytes)
                  : c.by_pieces  ? (c.download_bytes ? L"about " + HumanBytesW(c.download_bytes) + L" has changed" : L"nothing has changed")
                  : c.download_bytes == 0 ? L"downloaded · " + HumanBytesW(c.installed_bytes)
                                          : L"download " + HumanBytesW(c.download_bytes),
                  0};
        if (downloading) {
            if (dl && dli == (int)i) {
                r.state = 1;
                r.busy_text = true;
                if (dls == 2 && look) r.size = L"looking at what has changed";
                else if (dls == 2) r.size = L"checking the parts already here";
                else {
                    double sp = fake ? 48.0 * 1048576 : a.speed;
                    r.size = HumanBytesW(pd) + L" of " + HumanBytesW(pt);
                    if (sp > 1) {
                        wchar_t b[32];
                        swprintf(b, 32, L" · %.0f MB/s · ", sp / 1048576.0);
                        r.size += b + TimeLeft((double)(pt - std::min(pd, pt)) / sp);
                    }
                }
            } else if (dl && dli > (int)i) {
                r.size = L"downloaded";
            }
        } else {
            r.state = install_state((int)i);
            const bool rebuilding = fake ? a.fake_rebuilding : a.prog && a.prog->rebuilding.load();
            if (r.state == 1) { r.size = c.group == "hd" && rebuilding ? L"rebuilding textures" : L"installing"; r.busy_text = true; }
            else if (r.state == 2 && c.group == "hd") r.size = L"textures rebuilt · " + Grouped(c.lp.file_count ? c.lp.file_count : c.disk.count) + L" files";
            else if (r.state == 2) r.size = HumanBytesW(c.installed_bytes) + L" · " + Grouped(c.lp.file_count ? c.lp.file_count : c.disk.count) + L" files";
        }
        rows.push_back(r);
    }
    return rows;
}

// Draws up to `max_rows` lines from `y`; with more, the window follows the running line. With `scroll` (the done
// page), the list starts at its top and the wheel moves it: *scroll is the first row shown, clamped here, and a thin
// bar on the right shows the part in view (as on the options page).
void DrawRows(Draw& d, const std::vector<ListRow>& rows, float y, int max_rows, int anim_base, int* scroll = nullptr) {
    size_t first = 0;
    max_rows = std::max(1, max_rows);
    if (scroll) {
        *scroll = std::max(0, std::min(*scroll, (int)rows.size() - max_rows));
        first = (size_t)*scroll;
        if (d.record) d.app->done_view = D2D1::RectF(kL, y, kR, y + max_rows * 27.f);
    } else if (rows.size() > (size_t)max_rows) {
        size_t run = 0;
        for (size_t i = 0; i < rows.size(); ++i) if (rows[i].state != 2) { run = i; break; } else run = i;
        first = std::min(rows.size() - max_rows, run > 0 ? run - 1 : 0);
    }
    for (size_t i = first; i < rows.size() && i < first + max_rows; ++i) {
        const ListRow& r = rows[i];
        Anim& an = d.A(anim_base + (int)i);
        an.value = Ramp(an.value, r.state == 2 ? 1.f : 0.f, d.app->dt, 0.45f);
        float yy = y + (i - first) * 27.f;
        MiniStatus(d, kL + 9, yy + 11, r.state == 2 && an.value <= 0 ? 1 : r.state, an.value);
        D2D1_COLOR_F tc = r.state == 0 ? C(kDim) : r.state == 1 ? C(kText) : Mix(C(kText), C(kGrey), 0.25f);
        Fmt nf = r.state == 1 ? F_BodyBold : F_Path;
        d.Text(r.name, D2D1::RectF(kL + 28, yy, kR - 340, yy + 22), nf, tc);
        float kx = kL + 28 + std::min(d.Width(r.name, nf), kR - 340 - kL - 28) + 10;
        d.Text(r.kind, D2D1::RectF(kx, yy + 3, kR - 330, yy + 22), F_Tiny, C(kDim));
        d.Text(r.size, D2D1::RectF(kR - 400, yy + 2, kR, yy + 22), F_SmallRight, r.busy_text ? C(kAccent) : r.state == 0 ? C(kDim) : C(kGrey));
    }
    if (rows.size() > (size_t)max_rows && scroll) {
        // The scroll bar: a thin track and a thumb as long as the part that shows.
        float top = y, th = max_rows * 27.f - 6, n = (float)rows.size();
        float len = std::max(18.f, th * max_rows / n), pos = (float)first / std::max(1.f, n - max_rows);
        d.Fill(D2D1::RectF(kR + 10, top, kR + 14, top + th), 2, C(kPanel2));
        d.Fill(D2D1::RectF(kR + 10, top + (th - len) * pos, kR + 14, top + (th - len) * pos + len), 2, C(kAccent, 0.7f));
    } else if (rows.size() > (size_t)max_rows) {
        float yy = y + max_rows * 27.f;
        d.Text(L"(" + std::to_wstring(first + 1) + L" to " + std::to_wstring(std::min(rows.size(), first + max_rows)) + L" of " +
               std::to_wstring(rows.size()) + L")", D2D1::RectF(kL + 28, yy, kR, yy + 18), F_Tiny, C(kDim));
    }
}

// A young program's word on the setup's and the launcher's first page (Chris, 2026-12-29; in red in 1.0, calm since 1.1). To go with a
// later version.
void YoungNote(Draw& d, D2D1_RECT_F r, const std::wstring& head, const std::wstring& body) {
    d.Fill(r, 8, C(kPanel, 0.82f));
    d.Fill(r, 8, C(kAccent, 0.05f));
    d.Stroke(D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f), 7.5f, C(kAccent, 0.3f), 1);
    const float x = r.left + 16, w = d.Width(head, F_BodyBold);
    if (r.bottom - r.top < 44) {  // (one line)
        const float m = (r.top + r.bottom) / 2;
        d.Text(head, D2D1::RectF(x, m - 11, x + w + 4, m + 12), F_BodyBold, C(kAccent));
        d.Text(body, D2D1::RectF(x + w + 12, m - 9, r.right - 8, m + 11), F_Small, C(kText, 0.92f));
        return;
    }
    d.Text(head, D2D1::RectF(x, r.top + 9, r.right - 12, r.top + 32), F_BodyBold, C(kAccent));
    d.Text(body, D2D1::RectF(x, r.top + 33, r.right - 12, r.bottom - 4), F_Small, C(kText, 0.92f));
}

void PageWelcome(Draw& d) {
    App& a = *d.app;
    YoungNote(d, D2D1::RectF(kL, 50, kR, 126), L"Still young: you may find some bugs",
                     L"It is very playable, and much of what players reported since the first release is fixed. An older PC may still show glitches or run slowly. "
                     L"If you spot something, please report it: Report a Problem in the game's main menu (Ctrl + F1).");
    // The big mark on the right, inside the background's rings.
    float pulse = 0.5f + 0.5f * (float)sin(a.now * 1.3);
    d.Circle(760, 300, 92, C(kAccent, 0.035f + 0.02f * pulse));
    Mark(d, 760, 300, 150);
    d.Text(L"FA Remastered", D2D1::RectF(kL, 132, 640, 190), F_Title, C(kText));
    d.Text(L"A rebuilt engine, renderer and interface for Supreme Commander: Forged Alliance, played from your own game's files, with FAF or without it.",
           D2D1::RectF(kL, 196, 560, 260), F_Body, C(kGrey));
    // The build's chips.
    float x = kL, y = 266;
    auto chip = [&](const std::wstring& s, D2D1_COLOR_F text, D2D1_COLOR_F fill) {
        float w = d.Width(s, F_Small) + 24;
        d.Fill(D2D1::RectF(x, y, x + w, y + 28), 14, fill);
        d.Text(s, D2D1::RectF(x + 12, y + 5, x + w, y + 26), F_Small, text);
        x += w + 8;
    };
    if (!a.scanned) {
        chip(L"Reading the setup...", C(kGrey), C(kPanel2, 0.8f));
    } else if (!a.payload.problem.empty()) {
        chip(L"This setup is damaged: " + Widen(a.payload.problem), C(kBad), C(kBad, 0.12f));
    } else if (!a.payload.present) {
        chip(L"This setup holds no program files (a development build)", C(kWarn), C(kWarn, 0.12f));
    } else {
        chip(L"Build of " + LongDate(a.payload.date), C(kText), C(kPanel2, 0.9f));
        chip(Grouped(a.payload.count) + L" files \u00B7 " + HumanBytesW(a.payload.bytes), C(kGrey), C(kPanel2, 0.6f));
    }
    // "What this does", unfolding four plain lines.
    Anim& u = d.A(kIdAnimUnfold);
    u.value = Approach(u.value, a.unfolded ? 1.f : 0.f, a.dt, 0.07f);
    Anim& l = d.A(kIdWhat);
    bool hov = d.record && a.hover == kIdWhat;
    l.hover = Approach(l.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    std::wstring link = L"What this does";
    float lw = d.Width(link, F_Body);
    D2D1_RECT_F lr = D2D1::RectF(kL - 4, 320, kL + lw + 28, 346);
    d.Hit(kIdWhat, lr);
    D2D1_COLOR_F lc = Mix(C(kAccent), C(kAccentHi), l.hover);
    d.Text(link, D2D1::RectF(kL, 322, kL + lw + 4, 344), F_Body, lc);
    d.Line(kL, 343, kL + lw * (0.0f + l.hover), 343, C(kAccentHi, 0.8f), 1);
    // The chevron turns from right to down as the lines unfold.
    float cx = kL + lw + 14, cy = 333, ang = u.value * 1.5707963f;
    auto rot = [&](float px, float py) { return D2D1::Point2F(cx + px * cosf(ang) - py * sinf(ang), cy + px * sinf(ang) + py * cosf(ang)); };
    D2D1_POINT_2F ch[3] = {rot(-2.5f, -5), rot(2.5f, 0), rot(-2.5f, 5)};
    d.Partial(ch, 3, 1, lc, 1.6f);
    static const wchar_t* lines[] = {
        L"Reads your own Forged Alliance (and FAF, if used) and changes nothing in it.",
        L"Installs into a folder of its own, which you choose.",
        L"Keeps its settings, saved games and replays in a folder of its own.",
        L"Can be removed again, from Windows' Apps list or its uninstall.exe.",
    };
    for (int i = 0; i < 4; ++i) {
        float k = EaseOut((u.value - i * 0.12f) / 0.64f);
        if (k <= 0) continue;
        float yy = 358 + i * 27 + (1 - k) * 8;
        d.Circle(kL + 4, yy + 10, 2.5f, C(kAccent, k));
        d.Text(lines[i], D2D1::RectF(kL + 18, yy, 640, yy + 22), F_Body, C(kText, 0.86f * k));
    }
    Primary(d, kIdInstall, L"Install", Btn::Primary, a.scanned && a.payload.problem.empty());
}

void PageChecks(Draw& d) {
    App& a = *d.app;
    d.Text(L"Checking your game", D2D1::RectF(kL, 84, kR, 122), F_Heading, C(kText));
    d.Text(L"FA Remastered plays from your own game's files. It reads them and changes nothing of theirs.",
           D2D1::RectF(kL, 126, kR, 150), F_Body, C(kGrey));
    bool ready = a.scanned && !a.faf_busy;
    const FafCheck& f = a.faf;
    // With FAF or without: what the player clicked, before that what was found.
    const bool plain = a.args.ask.files == Files::Auto ? f.plain : a.args.ask.files == Files::Plain;
    Button(d, kIdWithFaf, D2D1::RectF(kL, 158, kL + 130, 192), L"With FAF", plain ? Btn::Secondary : Btn::Primary);
    Button(d, kIdWithoutFaf, D2D1::RectF(kL + 140, 158, kL + 270, 192), L"Without FAF", plain ? Btn::Primary : Btn::Secondary);
    d.Text(plain ? L"The original game, its own AIs and M28AI. FAF's mods need FAF."
                 : L"Forged Alliance Forever's units, balance and mods. You can change this later.",
           D2D1::RectF(kL + 286, 166, kR, 190), F_Small, C(kGrey));
    // (each detail: words before, a path, words after; the path is the part shortened when the line is too long)
    struct Row { const wchar_t* label; bool ok; std::wstring before, path, after; };
    const Row plain_row = {L"The game is there", f.game_ok, f.game_ok || !f.game.empty() ? L"" : L"Forged Alliance was not found on this PC", Join(f.game, L"gamedata"), L""};
    Row rows[4] = {
        {L"FAF is installed", f.faf_ok, L"", Join(f.faf, L"bin\\init_faf.lua"), L""},
        {L"FAF knows where the game is", f.fapath_ok, f.fapath_ok ? L"fa_path.lua names " : L"", f.fapath_ok ? f.game : Join(f.faf, L"fa_path.lua"),
         f.fapath_ok ? L"" : L" is missing or empty"},
        {L"The game's files are there", f.game_ok, f.fapath_ok ? L"" : L"(the game's folder is not known yet)", f.fapath_ok ? Join(f.game, L"gamedata") : L"", L""},
        {L"FAF's game files are there", f.nx2_ok, L"", Join(f.faf, L"gamedata"), L"  \u00B7  " + std::to_wstring(f.nx2_count) + L" .nx2 files"},
    };
    double base = std::max(a.faf_time, a.trans_t0);
    if (plain) rows[0] = plain_row;
    if (plain && f.game.empty()) rows[0].path.clear();
    for (int i = 0; i < (plain ? 1 : 4); ++i) {
        float y = 208 + i * 49.f;
        float t = ready ? (float)((a.now - base - 0.06 * i) / 0.42) : 0.f;
        float appear = ready ? EaseOut(t * 1.5f) : 1.f;
        Status(d, kL + 14, y + 20, ready ? (rows[i].ok ? 1 : 2) : 0, Clamp01(t));
        d.Text(rows[i].label, D2D1::RectF(kL + 44, y + 1, kR, y + 22), F_BodyBold, C(kText, 0.5f + 0.5f * appear));
        if (ready)
            PathLine(d, rows[i].before, rows[i].path, rows[i].after, D2D1::RectF(kL + 44, y + 23, kR, y + 42), F_PathSmall,
                     Mix(C(kGrey, 0), rows[i].ok ? C(kGrey) : C(kBad, 0.9f), appear));
    }
    bool all = ready && f.AllOk();
    if (ready && !all) {
        float k = EaseOut((float)((a.now - base - 0.3) / 0.3));
        D2D1_RECT_F p = D2D1::RectF(kL, 412 + (1 - k) * 10, kR, 516 + (1 - k) * 10);
        d.Fill(p, 10, C(kPanel, 0.92f * k));
        d.Stroke(p, 10, C(kLine, k));
        d.Text(plain ? L"FA Remastered needs Supreme Commander: Forged Alliance on this PC, installed on Steam for example. "
                       L"Install it, then check again; or choose its folder if it is somewhere else."
                     : L"To play with FAF (Forged Alliance Forever), install it and open any game or replay in it once, so that it "
                       L"has found your game. Then check again, or choose FAF's folder. Or play without FAF: the button above.",
               D2D1::RectF(p.left + 18, p.top + 14, p.right - 18, p.top + 58), F_Small, C(kText, 0.9f * k));
        float by = p.top + 58;
        if (plain) Button(d, kIdChooseGame, D2D1::RectF(p.left + 18, by, p.left + 230, by + 34), L"Choose the game's folder...", Btn::Secondary);
        else Button(d, kIdChooseFaf, D2D1::RectF(p.left + 18, by, p.left + 210, by + 34), L"Choose FAF's folder...", Btn::Secondary);
        if (!plain) Button(d, kIdGetFaf, D2D1::RectF(p.left + 220, by, p.left + 320, by + 34), L"Get FAF", Btn::Secondary);
        const float rx = p.left + (plain ? 240 : 330);
        Button(d, kIdRecheck, D2D1::RectF(rx, by, rx + 130, by + 34), L"Check again", Btn::Ghost);
    }
    Button(d, kIdBack, SecondaryRect(), L"Back", Btn::Secondary);
    Primary(d, kIdContinue, L"Continue", Btn::Primary, all);
}

// Rows that show: four, or three when the two switches of the textures and the ground sit under the list.
float RowsShown(const App& a) { return a.HasHd() || a.HasUltra() ? 3.f : kPackRows; }
float PackScrollMax(const App& a) { return std::max(0.f, a.Rows().size() * kPackRow - RowsShown(a) * kPackRow); }

// A switch: a small rounded track with a knob, its label, and a quiet line under it.
void Switch(Draw& d, int id, float x, float y, const std::wstring& label, const std::wstring& right, const std::wstring& line, bool on, bool enabled) {
    Anim& an = d.A(id);
    if (!an.init) { an.on = on ? 1.f : 0.f; an.init = true; }
    an.on = Approach(an.on, on ? 1.f : 0.f, d.app->dt, 0.06f);
    an.hover = Approach(an.hover, d.app->hover == id && enabled ? 1.f : 0.f, d.app->dt, 0.05f);
    D2D1_RECT_F tr = D2D1::RectF(x, y + 1, x + 34, y + 19);
    d.Fill(tr, 9, Mix(C(kPanel2), C(kAccent, enabled ? 1.f : 0.4f), an.on));
    d.Stroke(D2D1::RectF(tr.left + 0.5f, tr.top + 0.5f, tr.right - 0.5f, tr.bottom - 0.5f), 8.5f, C(kLine, 0.6f + 0.4f * an.hover));
    float kx = x + 9 + 16 * an.on;
    d.Circle(kx, y + 10, 6.5f, enabled ? C(kText) : C(kDim));
    float lw = d.Width(label, F_SmallBold);
    d.Text(label, D2D1::RectF(x + 46, y + 1, x + 46 + lw + 4, y + 20), F_SmallBold, enabled ? C(kText) : C(kDim));
    if (!right.empty()) d.Text(right, D2D1::RectF(kR - 340, y + 1, kR, y + 20), F_SmallRight, C(kGrey));
    if (!line.empty()) d.Text(line, D2D1::RectF(x + 46, y + 20, kR, y + 52), F_TinyWrap, C(kDim));
    if (enabled) d.Hit(id, D2D1::RectF(x - 4, y - 2, x + 46 + lw + 8, y + 22));
}

// A small rounded tag after a pack's name: its kind, or what the list says of it.
float Tag(Draw& d, float x, float mid, const std::wstring& text, D2D1_COLOR_F c) {
    float w = d.Width(text, F_Tiny) + 16;
    d.Fill(D2D1::RectF(x, mid - 10, x + w, mid + 10), 10, D2D1_COLOR_F{c.r, c.g, c.b, 0.13f});
    d.Text(text, D2D1::RectF(x + 8, mid - 8, x + w, mid + 9), F_Tiny, c);
    return x + w + 6;
}

void PageOptions(Draw& d) {
    App& a = *d.app;
    d.Text(L"Install options", D2D1::RectF(kL, 84, kR, 122), F_Heading, C(kText));
    d.Text(L"INSTALL FOLDER", D2D1::RectF(kL, 136, kR, 152), F_SmallBold, C(kDim));
    D2D1_RECT_F field = D2D1::RectF(kL, 156, kR - 128, 196);
    d.Fill(field, 8, C(kPanel, 0.95f));
    d.Stroke(D2D1::RectF(field.left + 0.5f, field.top + 0.5f, field.right - 0.5f, field.bottom - 0.5f), 7.5f,
             a.target_problem.empty() ? C(kLine) : C(kBad, 0.7f));
    PathLine(d, L"", a.target, L"", D2D1::RectF(field.left + 14, field.top + 10, field.right - 12, field.bottom - 8), F_Path, C(kText));
    Button(d, kIdBrowse, D2D1::RectF(kR - 116, 156, kR, 196), L"Browse...", Btn::Secondary);
    D2D1_RECT_F ir = D2D1::RectF(kL, 202, kR, 222);
    if (!a.target_problem.empty()) d.Text(Widen(a.target_problem), ir, F_PathSmall, C(kBad));
    else if (!a.notice.empty()) d.Text(Widen(a.notice), ir, F_PathSmall, C(kAccent));
    else if (a.tstate.needs_recovery) d.Text(L"An earlier install here was stopped half way: it is put back first, then this one installs.", ir, F_PathSmall, C(kGrey));
    else if (a.tstate.ours) d.Text(L"FA Remastered of " + LongDate(a.tstate.old_date) + L" is here: it is updated, and files you added stay.", ir, F_PathSmall, C(kGrey));
    else PathLine(d, L"Settings and replays are kept apart, in ", a.args.settings, L"", ir, F_PathSmall, C(kGrey));

    d.Text(L"ART PACKS", D2D1::RectF(kL, 240, kR, 256), F_SmallBold, C(kDim));
    const std::vector<size_t> rows = a.Rows();
    size_t n = rows.size();
    std::vector<int> nb = a.NeededBy();
    const bool switches = a.HasHd() || a.HasUltra();
    const float shown = RowsShown(a);
    // The list: four rows show (three above the switches); more scroll (the mouse wheel over it, a thin bar on its right).
    const D2D1_RECT_F view = D2D1::RectF(kL, kPackTop, kR, kPackTop + shown * kPackRow - 6);
    if (d.record) a.pack_view = view;
    a.pack_scroll = std::min(std::max(a.pack_scroll, 0.f), PackScrollMax(a));
    Anim& sc = d.A(kIdAnimScroll);
    sc.value = Approach(sc.value, a.pack_scroll, a.dt, 0.07f);
    if (!a.scanned) {
        d.Text(L"Looking for art packs...", D2D1::RectF(kL, kPackTop + 8, kR, kPackTop + 30), F_Small, C(kGrey));
    } else if (n == 0 && a.list_state != 0) {
        D2D1_RECT_F p = D2D1::RectF(kL, kPackTop, kR, kPackTop + 52);
        d.Fill(p, 8, C(kPanel, 0.7f));
        d.Text(L"No art packs to install. FA Remastered runs without them, with the game's own looks; packs can be added later "
               L"in the launcher, under Parts.", D2D1::RectF(kL + 16, kPackTop + 8, kR - 16, kPackTop + 50), F_Small, C(kGrey));
    }
    if (n > 0) {
        d.rt->PushAxisAlignedClip(view, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        d.clipping = true;
        d.clip = view;
    }
    for (size_t row = 0; row < n; ++row) {
        const size_t i = rows[row];
        const Choice& c = a.choices[i];
        float y = kPackTop + row * kPackRow - sc.value;
        if (y > view.bottom || y + kPackRow < view.top) continue;
        D2D1_RECT_F r = D2D1::RectF(kL, y, kR - (n > shown ? 14 : 0), y + kPackRow - 6);
        float mid = (r.top + r.bottom) / 2;
        d.Fill(r, 8, C(kPanel, 0.78f));
        int id = kIdPack + (int)i;
        if (a.Usable(i)) {
            // Ticked when chosen; a pack another one needs is ticked with it and cannot be unticked; an installed one
            // (the same sha256 as the list's) is shown as such and not offered again.
            bool installed = c.state == Choice::Installed;
            bool forced = nb[i] >= 0;
            bool ticked = !installed && ((i < a.on.size() && a.on[i]) || forced);
            std::wstring name = c.title;
            CheckBox(d, id, kL + 14, mid - 9, name, ticked, !installed && !forced);
            float x = kL + 14 + 30 + d.Width(name, F_Body) + 10;
            x = Tag(d, x, mid, KindTag(c), C(kAccent));
            if (installed) x = Tag(d, x, mid, L"installed", C(kGrey));
            else if (c.state == Choice::Update) x = Tag(d, x, mid, L"update", C(kWarn));
            if (forced) x = Tag(d, x, mid, L"needed by " + a.choices[nb[i]].title, C(kGrey));
            else if (c.optional && !installed) x = Tag(d, x, mid, L"optional", C(kDim));
            if (c.beside && !c.listed && a.list_state == 1) x = Tag(d, x, mid, L"not from the list", C(kWarn));
            if (installed && c.textures == "standard") x = Tag(d, x, mid, L"standard textures", C(kGrey));
            else if (installed && c.textures == "full") x = Tag(d, x, mid, L"full textures", C(kGrey));
            // (by where its bytes come from: beside the setup, the download folder of an earlier run, or the net)
            std::wstring size = installed ? L"installed · " + HumanBytesW(c.installed_bytes)
                              : c.FromBeside() ? L"beside the setup · " + HumanBytesW(c.installed_bytes)
                              : !a.Downloads(c) ? L"on disk · " + HumanBytesW(c.installed_bytes)
                              : c.download_bytes == 0 ? L"downloaded · " + HumanBytesW(c.installed_bytes)
                              : L"download " + HumanBytesW(c.download_bytes) + L" · " + HumanBytesW(c.installed_bytes) + L" installed";
            d.Text(size, D2D1::RectF(r.right - 300, mid - 9, r.right - 16, mid + 10), F_SmallRight, C(kGrey));
        } else if (c.absent) {
            // (a list from beside the setup, and not all of this part lies there)
            const size_t gone = c.Missing().size();
            d.Ring(kL + 23, mid, 9, C(kDim, 0.8f), 1.4f);
            d.Text(c.title, D2D1::RectF(kL + 44, mid - 10, kL + 44 + d.Width(c.title, F_Body) + 4, mid + 10), F_Body, C(kDim));
            d.Text(!gone ? L"goes with a part that is not here" : std::to_wstring(gone) + (gone == 1 ? L" file is" : L" files are") + L" not beside the setup",
                   D2D1::RectF(r.right - 340, mid - 9, r.right - 16, mid + 10), F_SmallRight, C(kWarn));
        } else {
            d.Ring(kL + 23, mid, 9, C(kBad, 0.8f), 1.4f);
            d.Cross(kL + 23, mid, 15, 1, C(kBad), 1.8f);
            std::wstring name = Widen(c.disk.name.empty() ? c.disk.file : c.disk.name);
            d.Text(name, D2D1::RectF(kL + 44, mid - 10, kL + 300, mid + 10), F_BodyBold, C(kDim));
            d.Text(L"Refused: " + Widen(c.disk.problem), D2D1::RectF(kL + 52 + std::min(250.f, d.Width(name, F_BodyBold)), mid - 9, r.right - 16, mid + 10), F_PathSmall, C(kBad, 0.9f));
        }
    }
    if (n > 0) {
        d.clipping = false;
        d.rt->PopAxisAlignedClip();
    }
    if (n > shown) {
        // The scroll bar: a thin track and a thumb as long as the part that shows.
        float th = view.bottom - view.top, total = n * kPackRow - 6;
        float len = std::max(24.f, th * th / total), pos = PackScrollMax(a) > 0 ? sc.value / PackScrollMax(a) : 0;
        d.Fill(D2D1::RectF(kR - 5, view.top, kR - 1, view.bottom), 2, C(kPanel2));
        d.Fill(D2D1::RectF(kR - 5, view.top + (th - len) * pos, kR - 1, view.top + (th - len) * pos + len), 2, C(kAccent, 0.7f));
    }
    // The list's line, quiet: being read; read, and from where (so the player sees the setup asked the net, and whom);
    // or could not be read, with Try again (the packs beside the setup still install).
    // (with the switches under the list, this line sits beside the heading, so that the switches have the room)
    const float ly = switches ? 241 : view.bottom + 6;
    const float lx = switches ? kL + 96 : kL;
    if (a.list_state == 0 && a.scanned) {
        d.Arc(lx + 7, ly + 9, 5.5f, (float)fmod(a.now * 5.0, 6.2831853), 1.7f, C(kAccent), 1.6f);
        const wchar_t t[] = L"Reading the list of art packs...";
        const float tw = d.Width(t, F_Tiny);
        d.Text(t, D2D1::RectF(lx + 20, ly, lx + 24 + tw, ly + 18), F_Tiny, C(kGrey));
        Button(d, kIdListSkip, D2D1::RectF(lx + tw + 32, ly - 4, lx + tw + 172, ly + 20), L"Go on without art", Btn::Ghost);
    } else if (a.list_state == 1 && a.list.beside) {
        // No connection: the files beside the setup; those that are missing by name, as many as the line holds.
        // (the full textures and the 8k ground are extras: that they are not here is no warning)
        std::vector<std::wstring> gone;
        bool no_hd = false;
        for (auto& c : a.choices)
            if (c.absent && c.optional) no_hd = no_hd || c.group == "hd";
            else if (c.local_only && c.state != Choice::Installed) for (const ListPart* q : c.Missing()) gone.push_back(Widen(q->name));
        const float room = kR - lx - 104;
        std::wstring t = a.list.online.empty() ? L"From the files beside the setup." : L"No online list: from the files beside the setup.";
        if (!gone.empty()) {
            size_t k = 0;
            std::wstring names;
            auto line = [&](size_t n, const std::wstring& s) { return t + L" Missing: " + s + (n < gone.size() ? L" and " + std::to_wstring(gone.size() - n) + L" more (see the log)" : L"") + L"."; };
            for (; k < gone.size(); ++k) {
                const std::wstring more = (k ? names + L", " : L"") + gone[k];
                if (k && d.Width(line(k + 1, more), F_Tiny) > room) break;
                names = more;
            }
            t = line(k, names);
        } else if (no_hd) t += a.HasHd() ? L" Some of the full textures are not here." : L" The full textures are not here.";
        const float tw = d.Width(t, F_Tiny);
        d.Text(t, D2D1::RectF(lx, ly, lx + tw + 4, ly + 18), F_Tiny, C(gone.empty() ? kDim : kWarn));
        Button(d, kIdListRetry, D2D1::RectF(lx + tw + 12, ly - 4, lx + tw + 100, ly + 20), L"Try again", Btn::Ghost);
    } else if (a.list_state == 1) {
        d.Text(L"List of art packs read from " + a.list_from, D2D1::RectF(lx, ly, kR, ly + 18), F_Tiny, C(kDim));
    } else if (a.list_state == 2) {
        std::wstring t = L"The list of art packs could not be read (" + Widen(a.list.brief) + L"); packs beside the setup still install.";
        float tw = d.Width(t, F_Tiny);
        d.Text(t, D2D1::RectF(lx, ly, lx + tw + 4, ly + 18), F_Tiny, C(kWarn));
        Button(d, kIdListRetry, D2D1::RectF(lx + tw + 12, ly - 4, lx + tw + 100, ly + 20), L"Try again", Btn::Ghost);
    } else if (a.list_skipped) {
        const wchar_t t[] = L"The list of art packs was not waited for: nothing of it is installed.";
        const float tw = d.Width(t, F_Tiny);
        d.Text(t, D2D1::RectF(lx, ly, lx + tw + 4, ly + 18), F_Tiny, C(kWarn));
        Button(d, kIdListRetry, D2D1::RectF(lx + tw + 12, ly - 4, lx + tw + 112, ly + 20), L"Read the list", Btn::Ghost);
    }
    // The two switches ("fapack 2"): the full textures and the 8k ground, each with what it is and what it adds.
    if (switches && a.scanned) {
        float wy = view.bottom + 8;
        if (a.HasHd()) {
            uint64_t dl = 0, inst = 0;
            size_t k = 0;
            a.SwitchBytes(true, dl, inst, k);
            uint64_t udl = 0, uinst = 0;
            size_t uk = 0;
            a.SwitchBytes(false, udl, uinst, uk);
            // (what Standard downloads: this run's downloads without what either switch adds)
            uint64_t base_dl = a.DownloadBytes(false);
            base_dl -= std::min(base_dl, (a.full_textures ? dl : 0) + (a.ultra_ground ? udl : 0));
            // A later run on an install with Standard: the switch adds the full textures alone (only the hd packs).
            const bool add = a.InstallIsStandard() && base_dl == 0;
            std::wstring label = add ? L"Add full textures" : L"Full textures";
            std::wstring right = k == 0 ? L"installed" : (dl ? L"+" + HumanBytesW(dl) + L" to download" : L"+" + HumanBytesW(inst) + L" on disk");
            std::wstring line = add ? L"Your install has Standard textures. Full adds the largest texture level of every unit and the ground (" +
                                          HumanBytesW(dl ? dl : inst) + L"); only those packs are fetched, the rest stays as it is."
                                    // (nothing said of downloading when nothing is downloaded: packs beside the setup)
                                    : (base_dl ? L"Standard textures: " + HumanBytesW(base_dl) + L" to download. " : std::wstring(L"Standard textures. ")) +
                                          L"Full textures add " + HumanBytesW(dl ? dl : inst) + (dl ? L" to download" : L" on disk") +
                                          L": the largest texture level of every unit and the ground; Standard looks the same from a normal camera "
                                          L"height and one step softer close up.";
            Switch(d, kIdFull, kL, wy, label, right, line, a.full_textures && k > 0, k > 0);
            wy += 54;
        }
        if (a.HasUltra()) {
            uint64_t dl = 0, inst = 0;
            size_t k = 0;
            a.SwitchBytes(false, dl, inst, k);
            std::wstring right = k == 0 ? L"installed" : (dl ? L"+" + HumanBytesW(dl) + L" to download" : L"+" + HumanBytesW(inst) + L" on disk");
            Switch(d, kIdUltra, kL, wy, L"Ultra ground", right,
                   L"The ground at 8k: " + HumanBytesW(dl ? dl : inst) + (dl ? L" more to download" : L" more on disk") + L"; for the Ultra ground option in the game.",
                   a.ultra_ground && k > 0, k > 0);
        }
    }
    // The space: a thin bar of what is needed (downloads and what is installed) against what is free; the totals follow
    // the switches at once.
    float sy = switches ? 490 : 456;
    uint64_t need = a.NeedBytes(), down = a.DownloadBytes();
    bool fits = a.Fits();
    std::wstring drive = a.target.size() >= 2 && a.target[1] == L':' ? a.target.substr(0, 2) : L"the drive";
    float frac = a.free_bytes ? (float)std::min(1.0, (double)need / (double)a.free_bytes) : 1.f;
    Anim& bar = d.A(kIdAnimBar + 1000);
    bar.value = Approach(bar.value, frac, a.dt, 0.12f);
    d.Fill(D2D1::RectF(kL, sy + 6, kL + 240, sy + 12), 3, C(kPanel2));
    d.Fill(D2D1::RectF(kL, sy + 6, kL + std::max(6.f, 240 * bar.value), sy + 12), 3, fits ? C(kAccent) : C(kBad));
    std::wstring sp = (down ? L"Download " + HumanBytesW(down) + L" · " : L"") + L"Needs " + HumanBytesW(need) + L" · " + HumanBytesW(a.free_bytes) + L" free on " + drive;
    d.Text(sp, D2D1::RectF(kL + 256, sy - 1, kR, sy + 19), F_Small, fits ? C(kGrey) : C(kBad));
    const float shy = switches ? 514 : 502;
    if (!fits) d.Text(L"There is not enough space: choose another folder or fewer art packs.", D2D1::RectF(kL, sy + 20, kR, sy + 38), F_Small, C(kBad));
    else if (a.args.shortcuts) {
        CheckBox(d, kIdStartMenu, kL, shy, L"Start menu shortcut", a.start_menu);
        CheckBox(d, kIdDesktop, kL + 230, shy, L"Desktop shortcut", a.desktop);
    } else {
        d.Text(L"Shortcuts are off for this run (/noshortcuts).", D2D1::RectF(kL, shy, kR, shy + 20), F_Small, C(kDim));
    }
    Button(d, kIdBack, SecondaryRect(), L"Back", Btn::Secondary);
    Primary(d, kIdInstallNow, L"Install", Btn::Primary, a.CanInstall());
}

void PageInstalling(Draw& d) {
    App& a = *d.app;
    bool un = a.args.uninstall;
    const bool fake = a.fake_progress;
    int dls = fake ? a.fake_dl_state : a.prog ? a.prog->dl_state.load() : 0;
    const bool downloading = !un && (dls == 1 || dls == 2);
    uint64_t done = fake ? a.fake_done : a.prog ? a.prog->done.load() : 0;
    uint64_t total = fake ? a.fake_total : a.prog ? a.prog->total.load() : 0;
    if (downloading) {
        // (while downloading, the bar and the numbers are the downloads': bytes asked of the net in this run)
        done = fake ? a.fake_dl_done : a.prog->dl_done.load();
        total = fake ? a.fake_dl_total : a.prog->dl_total.load();
    }
    const uint64_t look = !fake && downloading && a.prog ? a.prog->look_total.load() : 0;
    if (look) done = a.prog->look_done, total = look;  // (an update in pieces: what is here is looked at first)
    int phase = fake ? a.fake_phase : a.prog ? a.prog->phase.load() : 0;
    std::string item = fake ? a.fake_item : a.prog ? a.prog->Item() : "";
    bool cancelling = phase == 4 || (a.prog && a.prog->cancel && !fake);
    float frac = total ? (float)std::min(1.0, (double)done / (double)total) : 0.f;
    if (phase >= 3 && !cancelling && !downloading) frac = 1;
    d.Text(!a.job.empty() ? a.job : un ? L"Removing FA Remastered" : L"Installing FA Remastered", D2D1::RectF(kL, 84, kR - 200, 122), F_Heading, C(kText));
    if (!a.job.empty()) d.Text(a.job_sub, D2D1::RectF(kL, 128, kR - 200, 150), F_Path, C(kGrey));
    else PathLine(d, un ? L"from " : L"into ", a.target, L"", D2D1::RectF(kL, 128, kR - 200, 150), F_Path, C(kGrey));
    Anim& bar = d.A(downloading ? kIdAnimBar + 2000 : kIdAnimBar);
    bar.value = Approach(bar.value, frac, a.dt, 0.12f);
    wchar_t pct[16];
    swprintf(pct, 16, L"%d%%", (int)floorf(bar.value * 100 + 0.5f));
    d.Text(pct, D2D1::RectF(kR - 200, 196, kR, 252), F_Percent, cancelling ? C(kGrey) : C(kText));
    const bool rebuilding = !un && (fake ? a.fake_rebuilding : a.prog && a.prog->rebuilding.load());
    const wchar_t* ph = a.checking ? (cancelling ? L"Cancelling" : L"Looking at the files")
                      : cancelling ? (downloading ? L"Cancelling: the parts fetched so far are kept" : L"Cancelling: removing what this run wrote")
                      : downloading ? (look ? L"Looking at what has changed" : dls == 2 ? L"Checking the parts already here" : a.args.launcher ? L"Downloading" : L"Downloading the art packs")
                      : phase == 0 ? L"Preparing"
                      : phase == 1 ? (un ? L"Removing files" : rebuilding ? L"Rebuilding the full textures" : L"Copying and checking files")
                      : phase == 2 ? L"Putting the files in place"
                                   : L"Finishing";
    d.Text(ph, D2D1::RectF(kL, 226, kR - 220, 248), F_BodyBold, C(kText));
    // The bar: eased to its value, with a soft sheen moving across the filled part.
    const float by = 266;
    D2D1_RECT_F track = D2D1::RectF(kL, by, kR, by + 10);
    d.Fill(track, 5, C(kPanel2));
    float fx = kL + (kR - kL) * bar.value;
    if (fx > kL + 1) {
        D2D1_RECT_F fill = D2D1::RectF(kL, by, fx, by + 10);
        d.Fill(fill, 5, cancelling ? C(kGrey, 0.6f) : C(kAccent));
        float period = 1.7f, w = 160;
        float s = (float)fmod(a.now, period) / period;
        float sx = kL - w + (fx - kL + 2 * w) * s;
        d.tr->sheen->SetStartPoint(D2D1::Point2F(sx, 0));
        d.tr->sheen->SetEndPoint(D2D1::Point2F(sx + w, 0));
        d.rt->PushAxisAlignedClip(fill, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        d.rt->FillRoundedRectangle(D2D1::RoundedRect(fill, 5, 5), d.tr->sheen);
        d.rt->PopAxisAlignedClip();
        d.Fill(D2D1::RectF(fx - 3, by - 3, fx + 3, by + 13), 3, C(kAccentHi, cancelling ? 0.f : 0.5f));
    }
    if (!item.empty()) d.Text(FitPath(d, Widen(item), F_PathSmall, kR - kL), D2D1::RectF(kL, by + 22, kR, by + 42), F_PathSmall, C(kGrey));
    if (!un) {
        double sp = a.fake_progress ? (downloading ? 48.0 : 412.0) * 1048576 : a.speed;
        std::wstring stats = HumanBytesW(done) + L" of " + HumanBytesW(total) + (look ? L" looked at" : downloading ? L" downloaded" : L"");
        if (phase == 2 && !downloading && !cancelling) {
            // (putting in place: the files placed so far, of how many; the line above names the file)
            uint64_t pl = fake ? a.fake_placed : a.prog ? a.prog->placed.load() : 0, tp = fake ? a.fake_to_place : a.prog ? a.prog->to_place.load() : 0;
            stats = Grouped(pl) + L" of " + Grouped(tp) + L" files in place";
        }
        if (sp > 1 && (phase == 1 || downloading) && !cancelling && !(downloading && dls == 2)) {
            wchar_t b[96];
            double left = (double)(total - std::min(done, total)) / sp;
            swprintf(b, 96, L" \u00B7 %.0f MB/s \u00B7 about %s left", sp / 1048576.0,
                     left < 60 ? (std::to_wstring((int)ceil(left)) + L" s").c_str() : (std::to_wstring((int)ceil(left / 60)) + L" min").c_str());
            stats += b;
        }
        d.Text(stats, D2D1::RectF(kL, by + 44, kR, by + 64), F_Small, C(kDim));
        // What is being installed: the program, then each chosen pack; a tick draws itself as each one is done.
        if (const std::vector<ListRow> rows = InstallRows(a, false); !rows.empty()) {
            d.Line(kL, 354, kR, 354, C(kLine, 0.6f), 1);
            d.Text(L"WHAT IS INSTALLED", D2D1::RectF(kL, 366, kR, 382), F_SmallBold, C(kDim));
            DrawRows(d, rows, 390, 5, 200);
        }
    }
    Primary(d, kIdCancel, cancelling ? L"Cancelling..." : L"Cancel", Btn::Secondary, !un && !cancelling && (phase <= 2 || downloading), 140);
}

// Label-value lines; a value marked as a path is shortened in the middle.
struct Fact { std::wstring label, value; bool path; };

void FactRows(Draw& d, float y, const std::vector<Fact>& rows, double appear_t0) {
    for (size_t i = 0; i < rows.size(); ++i) {
        float k = EaseOut((float)((d.app->now - appear_t0 - 0.05 * i) / 0.3));
        float yy = y + i * 30 + (1 - k) * 6;
        d.Text(rows[i].label, D2D1::RectF(kL, yy + 1, kL + 130, yy + 20), F_Small, C(kDim, k));
        std::wstring v = rows[i].path ? FitPath(d, rows[i].value, F_Path, kR - kL - 130) : rows[i].value;
        d.Text(v, D2D1::RectF(kL + 130, yy, kR, yy + 22), F_Path, C(kText, k));
    }
}

void PageDone(Draw& d) {
    App& a = *d.app;
    bool un = a.args.uninstall;
    bool ok = un ? a.uresult.code == kExitOk : a.result.code == kExitOk;
    float t = (float)((a.now - a.trans_t0 - 0.08) / 0.5);
    Status(d, kL + 22, 108, ok ? 1 : 2, Clamp01(t));
    d.Text(un ? (ok ? L"FA Remastered was removed" : L"The removal did not finish")
              : (ok ? L"FA Remastered is installed" : a.args.launcher ? L"That could not be finished" : L"The install did not finish"),
           D2D1::RectF(kL + 56, 88, kR, 128), F_Heading, C(kText));
    double t0 = a.trans_t0 + 0.15;
    if (un) {
        std::vector<Fact> rows = {
            {L"Folder", a.target, true},
            {L"Files", Grouped(a.uresult.removed) + L" files removed", false},
        };
        if (a.uresult.left) rows.push_back({L"Left", Grouped(a.uresult.left) + L" files that were not the setup's stay in the folder", false});
        if (!a.uresult.settings_note.empty())
            rows.push_back({L"Settings", L"kept, not removed: " + Widen(a.uresult.settings_note), false});
        else
            rows.push_back({L"Settings", a.uresult.settings_removed ? L"removed" : L"kept in " + a.args.settings, !a.uresult.settings_removed});
        const bool stays = ok && !a.uresult.stays.empty();
        if (stays) rows.push_back({L"To delete", a.uresult.stays + L" stays: it can't delete itself. You can delete " + (a.uresult.left ? L"that file." : L"the folder."), false});
        FactRows(d, 160, rows, t0);
        if (!ok) {  // (whole sentences: over as many lines as they need)
            const float y = 172 + 30.f * rows.size(), h = d.Height(Widen(a.uresult.error), F_Body, kR - kL);
            d.Text(Widen(a.uresult.error), D2D1::RectF(kL, y, kR, y + h + 4), F_Body, C(kText));
        }
        if (stays) Button(d, kIdOpenInstall, SecondaryRect(140, 210), L"Open the folder and close", Btn::Secondary);
        Primary(d, kIdUninstallClose, L"Close", Btn::Primary, true, 140);
        return;
    }
    if (ok) {
        std::wstring sc;
        for (auto& s : a.result.shortcuts) {  // (the Start menu has two: said once)
            const std::wstring where = Lower(s).find(L"desktop") != std::wstring::npos ? L"Desktop" : L"Start menu";
            if (sc.find(where) == std::wstring::npos) sc += (sc.empty() ? L"" : L" and ") + where;
        }
        std::vector<Fact> facts = {{L"Folder", a.target, true}, {L"Shortcuts", sc.empty() ? L"none" : sc, false}};
        // Where the packs' bytes came from: beside the setup, and downloaded (only when something was: never "0 bytes").
        // (one line: "5 packs from beside the setup", "2 packs downloaded, 1.2 GB in 40 s (30 MB/s)", or both)
        {
            std::wstring line;
            if (!a.result.beside.empty()) {
                size_t n = a.result.beside.size();
                line = std::to_wstring(n) + (n == 1 ? L" pack" : L" packs") + L" from beside the setup";
            }
            if (!a.result.fetched.empty()) {
                size_t n = a.result.fetched.size();
                wchar_t b[200];
                double mbs = a.result.download_seconds > 0 ? a.result.downloaded / 1048576.0 / a.result.download_seconds : 0;
                if (a.result.downloaded > 0)
                    swprintf(b, 200, L"%zu pack%s downloaded, %s in %.0f s (%.0f MB/s)", n, n == 1 ? L"" : L"s",
                             HumanBytesW(a.result.downloaded).c_str(), a.result.download_seconds, mbs);
                else
                    swprintf(b, 200, L"%zu pack%s from the parts an earlier run downloaded", n, n == 1 ? L"" : L"s");
                line += (line.empty() ? L"" : L" · ") + std::wstring(b);
            }
            if (!line.empty()) facts.push_back({L"Packs", line, false});
        }
        // Standard or Full: what the base packs of this run (and the packs installed before) now hold.
        {
            bool full = false, standard = false, ultra = false;
            for (auto& p : a.result.packs) {
                full = full || p.textures == "full";
                standard = standard || (p.textures == "standard" && p.group.empty());
                ultra = ultra || p.group == "ultra";
            }
            if (full || standard || ultra)
                facts.push_back({L"Textures", std::wstring(full ? L"Full (the originals, rebuilt from the full-texture packs)"
                                                       : standard ? L"Standard (one level below the largest; Full can be added later)"
                                                                  : L"") +
                                                  (ultra ? std::wstring(full || standard ? L" · " : L"") + L"the ground at 8k (Ultra)" : L""),
                                 false});
        }
        FactRows(d, 150, facts, t0);
        float iy = 150 + facts.size() * 30.f + 12;
        d.Text(L"INSTALLED", D2D1::RectF(kL, iy, kR, iy + 16), F_SmallBold, C(kDim));
        DrawRows(d, InstallRows(a, true), iy + 22, (int)((381 - iy - 22) / 27), 300, &a.done_first);
        // First use, in four quiet lines.
        float hy = 401;
        d.Line(kL, hy - 10, kR, hy - 10, C(kLine, 0.6f), 1);
        auto help = [&](const std::wstring& head, const std::wstring& before, const std::wstring& path, const std::wstring& after) {
            d.Circle(kL + 4, hy + 10, 2.5f, C(kAccent, 0.8f));
            float hw = d.Width(head, F_SmallBold) + 6;
            d.Text(head, D2D1::RectF(kL + 16, hy + 2, kL + 16 + hw, hy + 20), F_SmallBold, C(kGrey));
            PathLine(d, before, path, after, D2D1::RectF(kL + 16 + hw, hy + 1, kR, hy + 20), F_PathSmall, C(kGrey));
            hy += 23;
        };
        help(L"Report a Problem:", L"Ctrl + F1 in the game.", L"", L"");
        help(L"Settings:", L"Options in the main menu; yours are kept in ", a.args.settings, L".");
        help(L"To remove:", L"Windows Settings > Apps, or uninstall.exe in the folder.", L"", L"");
        help(L"FA Remastered is free.", L"If you paid for it, someone tricked you. Official page: github.com/invictus-1/FA-Remaster", L"", L"");
        if (a.result.foreign_replaced)
            d.Text(Grouped(a.result.foreign_replaced) + L" files of yours were at places the game needs: they are kept in the folder \"your files\".",
                   D2D1::RectF(kL, 496, kR, 514), F_Small, C(kWarn));
        else if (!a.result.left_out.empty()) d.Text(Widen(a.result.left_out), D2D1::RectF(kL, 496, kR, 514), F_Small, C(kWarn));
        if (!a.start_problem.empty()) d.Text(Widen(a.start_problem), D2D1::RectF(kL, 496, kR, 514), F_Small, C(kBad));
        Button(d, kIdDoneClose, SecondaryRect(200), L"Close", Btn::Secondary);
        Primary(d, kIdStart, L"Start FA Remastered", Btn::Primary, true, 200);
    } else {
        float k = EaseOut((float)((a.now - t0) / 0.3));
        float h = d.Height(Widen(a.result.error), F_Body, kR - kL);
        d.Text(Widen(a.result.error), D2D1::RectF(kL, 160, kR, 160 + h + 4), F_Body, C(kText, k));
        float y = 168 + h;
        d.Text(a.result.restored ? L"The folder was left as it was before the run."
                                 : a.args.launcher ? L"The next start puts the rest back. Close whatever may hold the files (the game, a virus scan) before it."
                                 : L"Run the setup again and press Install: it puts the rest back first. Close whatever may hold the files before it.", D2D1::RectF(kL, y, kR, y + 22), F_Body, C(kGrey, k));
        if (!a.result.missing.empty()) {
            std::wstring miss;
            for (auto& n : a.result.missing) miss += (miss.empty() ? L"" : L", ") + Widen(n);
            y += 26;
            d.Text(L"Still to download: " + miss + L" (the next run goes on from the parts kept)", D2D1::RectF(kL, y, kR, y + 22), F_Small, C(kWarn, k));
        }
        d.Text(L"LOG", D2D1::RectF(kL, y + 40, kR, y + 56), F_SmallBold, C(kDim, k));
        PathLine(d, L"", a.log_path, L"", D2D1::RectF(kL, y + 58, kR, y + 78), F_Path, C(kGrey, k));
        Button(d, kIdDoneClose, SecondaryRect(180), L"Close", Btn::Secondary);
        Primary(d, kIdToOptions, a.args.launcher ? L"Back" : L"Back to options", Btn::Primary, true, 180);
    }
}

void PageUninstall(Draw& d) {
    App& a = *d.app;
    Mark(d, 760, 300, 150, 0.55f);
    d.Text(L"Remove FA Remastered?", D2D1::RectF(kL, 120, 640, 160), F_Heading, C(kText));
    PathLine(d, L"from ", a.target, L"", D2D1::RectF(kL, 166, 620, 188), F_Path, C(kGrey));
    d.Text(std::wstring(L"This removes the files this setup installed, its shortcuts and its entry in Windows' Apps list. ") +
           L"Files you added to the folder stay, and so does the game." +
               (a.in_install && a.tstate.ours ? L" So does " + (a.shot ? L"uninstall.exe" : LeafName(ExePath())) + L": it can't delete itself." : std::wstring()),
           D2D1::RectF(kL, 208, 600, 270), F_Body, C(kGrey));
    // Only a folder with the setup's marker holds an install: anything else is not touched, and Remove stays off.
    bool ours = a.tstate.ours;
    if (!ours) d.Text(a.in_install && a.tstate.empty ? L"FA Remastered is not in this folder any more: you can delete this program."
                                   : L"No install of FA Remastered was found in this folder: nothing here will be touched.", D2D1::RectF(kL, 276, 640, 296), F_Small, C(kBad));
    CheckBox(d, kIdRemoveSettings, kL, 300, L"Also remove my settings, saved games and replays", a.remove_settings, ours);
    PathLine(d, L"", a.args.settings, L"", D2D1::RectF(kL + 28, 326, 640, 346), F_PathSmall, C(kDim));
    Button(d, kIdKeep, SecondaryRect(150, 120), L"Keep it", Btn::Secondary);
    Primary(d, kIdRemove, L"Remove", Btn::Primary, ours, 150);
}

#include "launcher_pages.h"

void DrawPage(Draw& d, Page p) {
    switch (p) {
        case Page::Home: PageHome(d); break;
        case Page::Parts: PageParts(d); break;
        case Page::News: PageNews(d); break;
        case Page::Help: PageHelp(d); break;
        case Page::Welcome: PageWelcome(d); break;
        case Page::Checks: PageChecks(d); break;
        case Page::Options: PageOptions(d); break;
        case Page::Installing: PageInstalling(d); break;
        case Page::Done: PageDone(d); break;
        case Page::Uninstall: PageUninstall(d); break;
        default: break;
    }
}

// The main button of the old and the new page, drawn once in its place: it does not slide; its width, colours and
// word change over the page change (the old word fades out in the first half, the new one in during the second).
void SharedPrimary(Draw& d, float e) {
    App& a = *d.app;
    const PrimarySpec& o = a.prim_old;
    const PrimarySpec& n = a.prim_cur;
    if (!o.set && !n.set) return;
    Anim& an = d.A(kIdAnimShared);
    bool hov = n.set && n.enabled && a.hover == n.id;
    bool prs = hov && a.press == n.id;
    if (!an.init && n.set) { an.on = n.enabled ? 1.f : 0.f; an.init = true; }
    an.hover = Approach(an.hover, hov ? 1.f : 0.f, a.dt, 0.05f);
    an.press = Approach(an.press, prs ? 1.f : 0.f, a.dt, 0.025f);
    if (n.set) an.on = Approach(an.on, n.enabled ? 1.f : 0.f, a.dt, 0.08f);
    if (n.set && n.enabled) d.Hit(n.id, PrimaryRect(n.width));
    bool both = o.set && n.set;
    float w = both ? o.width + (n.width - o.width) * e : n.set ? n.width : o.width;
    float alpha = both ? 1.f : n.set ? e : 1 - e;
    Look ln = ButtonLook(n.kind, an.hover, an.on), lo = ButtonLook(o.kind, 0, o.enabled ? 1.f : 0.f);
    Look l = both ? MixLook(lo, ln, e) : n.set ? ln : lo;
    D2D1_RECT_F q = ButtonBody(d, PrimaryRect(w), an.hover, an.press, l, alpha);
    float ko = both ? 1 - Clamp01(e * 2) : (n.set ? 0.f : alpha), kn = both ? Clamp01(e * 2 - 1) : (n.set ? alpha : 0.f);
    if (both && o.label == n.label) ko = 0, kn = 1;
    D2D1_COLOR_F tc = l.text;
    if (ko > 0) { D2D1_COLOR_F c = Mix(ButtonLook(o.kind, 0, o.enabled ? 1.f : 0.f).text, tc, e); c.a *= ko; d.Text(o.label, q, F_Button, c); }
    if (kn > 0) { D2D1_COLOR_F c = tc; c.a *= kn; d.Text(n.label, q, F_Button, c); }
}

// The whole window for the time a.now. `rounded` clears the corners to transparent (the pictures); on screen the
// system rounds the window itself.
void DrawApp(ID2D1RenderTarget* rt, TargetRes& tr, Res& res, App& a, bool rounded) {
    Draw d{rt, &tr, &res, &a, false};
    a.hits.clear();
    a.prim_old = PrimarySpec{};
    a.prim_cur = PrimarySpec{};
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->Clear(rounded ? C(0, 0) : C(kBg));
    rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), res.window_shape), tr.layer[0]);
    Background(d);
    // The page change: the old page slides out and fades, the new one slides in, 200 ms, eased.
    float p = Clamp01((float)((a.now - a.trans_t0) / 0.2));
    float e = EaseOut(p);
    auto layer_page = [&](Page pg, float dx, float alpha, bool record, ID2D1Layer* layer) {
        // (the current page is laid out even while it is still invisible: its buttons take clicks from the first instant)
        if (pg == Page::None || (alpha <= 0.001f && !record)) return;
        d.record = record;
        rt->SetTransform(D2D1::Matrix3x2F::Translation(dx, 0));
        if (alpha < 0.999f) rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), alpha), layer);
        DrawPage(d, pg);
        if (alpha < 0.999f) rt->PopLayer();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
    };
    if (p < 1) layer_page(a.prev, -a.dir * 36.f * e, 1 - e, false, tr.layer[1]);
    // While the old page leaves, the new page is already the one that takes clicks.
    if (p < 1) layer_page(a.page, a.dir * 36.f * (1 - e), e, true, tr.layer[2]);
    else layer_page(a.page, 0, 1, true, tr.layer[2]);
    d.record = true;
    SharedPrimary(d, p < 1 ? e : 1.f);
    TitleStrip(d);
    if (a.args.launcher) { if (a.page != Page::Installing && a.page != Page::Done) LauncherNav(d); }
    else if (!a.args.uninstall && a.page != Page::None) Steps(d);
    rt->PopLayer();
    d.Stroke(D2D1::RectF(0.5f, 0.5f, kW - 0.5f, kH - 0.5f), 8, C(0x2A3A58, 0.9f), 1);
}

// ---- Commands ----------------------------------------------------------------------------------------------------

bool PickFolder(HWND owner, const std::wstring& start, const wchar_t* title, std::wstring& out) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return false;
    DWORD o = 0;
    dlg->GetOptions(&o);
    dlg->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title);
    std::wstring s = start;
    while (!s.empty() && !IsDir(s)) { std::wstring p = Parent(s); if (p == s) break; s = p; }
    IShellItem* si = nullptr;
    if (!s.empty() && SUCCEEDED(SHCreateItemFromParsingName(s.c_str(), nullptr, IID_PPV_ARGS(&si)))) { dlg->SetFolder(si); si->Release(); }
    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* r = nullptr;
        if (SUCCEEDED(dlg->GetResult(&r))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p) { out = p; ok = true; CoTaskMemFree(p); }
            r->Release();
        }
    }
    dlg->Release();
    return ok;
}

void StartFafCheck(App& a) {
    if (a.faf_busy) return;  // (one check at a time; its answer comes)
    a.faf_busy = true;
    HWND h = a.hwnd;
    FilesAsk f = a.args.ask;
    if (a.faf_thread.joinable()) a.faf_thread.join();  // (the last one has answered: it ends at once)
    a.faf_thread = std::thread([h, f] {
        FafCheck* r = nullptr;
        try { r = new FafCheck(CheckFiles(f)); } catch (...) { r = new FafCheck(); r->asked = f; r->plain = f.files == Files::Plain; r->problem = "The game's files could not be read."; }
        if (!PostMessageW(h, WM_APP_FAF, 0, (LPARAM)r)) delete r;
    });
}

void StartWork(App& a) {
    a.prog = std::make_unique<Progress>();
    a.running = true;
    a.have_result = false;
    a.speed = 0;
    a.speed_t = a.now;
    a.speed_bytes = 0;
    HWND h = a.hwnd;
    Progress* pr = a.prog.get();
    if (a.args.uninstall) {
        UninstallOptions o;
        o.target = a.target;
        o.settings = a.args.settings;
        o.remove_settings = a.remove_settings;
        o.allow_registry = a.args.registry;
        o.allow_shortcuts = a.args.shortcuts;
        a.worker = std::thread([h, pr, o] {
            UninstallResult* r = new UninstallResult;
            try {
                *r = RunUninstall(o, *pr);
            } catch (const std::exception& e) {
                r->code = kExitUninstallFailed;
                r->error = std::string("an unexpected error: ") + e.what();
                Log("uninstall FAILED: %s", r->error.c_str());
            } catch (...) {
                r->code = kExitUninstallFailed;
                r->error = "an unexpected error";
                Log("uninstall FAILED: an unexpected error");
            }
            PostMessageW(h, WM_APP_FINISHED, 1, (LPARAM)r);
        });
    } else {
        // What is chosen, with every pack's requires before it (download.h Select); then the run downloads what is
        // not on disk and installs everything as one transaction (RunWithDownloads), on this worker.
        std::vector<int> nb = a.NeededBy();
        std::string want;
        for (size_t i = 0; i < a.choices.size(); ++i)
            if (a.Chosen(i, nb)) want += (want.empty() ? "" : ",") + a.choices[i].name;
        SelectOptions so;
        so.textures = a.full_textures ? "full" : "standard";
        so.ultra = a.ultra_ground;
        Selection sel = Select(a.choices, want.empty() ? "none" : want, a.list_state == 1 ? &a.list : nullptr, so);
        if (!sel.error.empty()) {
            a.running = false;
            a.notice = sel.error;
            return;
        }
        for (auto& l : sel.lines) Log("%s", l.c_str());
        a.chosen.clear();
        for (size_t i : sel.order) a.chosen.push_back(a.choices[i]);
        SettleSizes(a.chosen);
        InstallOptions o;
        o.target = a.target;
        o.faf = a.faf.faf;
        o.files = a.faf.plain ? Files::Plain : Files::Faf;
        if (a.faf.plain) o.game = a.faf.game;
        o.start_menu = a.args.shortcuts && a.start_menu;
        o.desktop = a.args.shortcuts && a.desktop;
        o.registry = a.args.registry;
        o.keep_previous = true;
        Payload pay = a.payload;
        std::vector<Choice> choices = a.choices;
        std::vector<size_t> order = sel.order;
        a.worker = std::thread([h, pr, o, pay, choices, order] {
            InstallResult* r = new InstallResult;
            try {
                *r = RunWithDownloads(pay, o, choices, order, false, *pr);
            } catch (const std::exception& e) {
                r->code = kExitFailed, r->restored = false;
                r->error = std::string("An unexpected error stopped the install (") + e.what() + "); see the log.";
                Log("install FAILED: %s", e.what());
            } catch (...) {
                r->code = kExitFailed, r->restored = false;
                r->error = "An unexpected error stopped the install; see the log.";
                Log("install FAILED: an unexpected error");
            }
            PostMessageW(h, WM_APP_FINISHED, 0, (LPARAM)r);
        });
    }
    Go(a, Page::Installing);
}

// The list of art packs, read on a worker (never on the window's thread): /list=, else (unless /offline) the
// release's address. The choices are made there too, since matching a pack beside the setup
// with the list's reads that pack whole for its sha256.
struct ListResult { PackList list; std::vector<Choice> choices; int state = 2; std::wstring from; };

std::wstring HostOf(const std::wstring& url) {
    size_t s = url.find(L"://");
    if (s == std::wstring::npos) return url;
    std::wstring h = url.substr(s + 3);
    h = h.substr(0, h.find_first_of(L"/:?#"));
    size_t at = h.rfind(L'@');
    return at == std::wstring::npos ? h : h.substr(at + 1);
}

void StartList(App& a) {
    if (a.list_state == 0 && a.list_thread.joinable()) return;  // (a read is under way)
    if (a.list_thread.joinable()) a.list_thread.join();         // (the last read has answered or was stopped: it ends at once)
    a.list_state = 0;
    a.list_skipped = false;
    const int run = ++a.list_run;
    HWND h = a.hwnd;
    std::wstring exe = ExePath(), target = a.target;
    std::vector<PackInfo> packs = a.packs;
    GuiArgs args = a.args;
    std::shared_ptr<std::atomic<bool>> stop = a.list_cancel;
    a.list_thread = std::thread([h, exe, target, packs, args, stop, run] {
        auto* r = new ListResult;
        if (args.launcher) {
            try {
                Http http;
                const std::wstring src = args.list.empty() ? std::wstring(kDefaultListUrl) : args.list;
                if (args.offline) r->list.brief = r->list.error = "/offline";
                else r->list = ReadPackList(src, http, stop.get());
                r->state = r->list.ok ? 1 : 2;
                r->from = HostOf(src);
                if (!*stop) r->choices = LauncherChoices(r->list.ok ? &r->list : nullptr, target);
            } catch (...) {
                r->state = 2;
                r->list = PackList{};
                r->list.brief = r->list.error = "an unexpected error";
            }
            if (*stop || !PostMessageW(h, WM_APP_LIST, (WPARAM)run, (LPARAM)r)) delete r;
            return;
        }
        try {
            const std::wstring here = Parent(exe);
            Http http;
            r->list = ReadSetupList(args.list, args.offline, here, http, stop.get());
            const std::wstring src = r->list.source;
            if (src.empty()) {
                r->state = 3;
                r->choices = BuildChoices(nullptr, packs, here, target);
            } else {
                r->state = r->list.ok ? 1 : 2;
                // (the host of an address; for a file, whether it is the packs.json lying beside the setup or another)
                r->from = IsUrl(src) ? HostOf(src)
                          : Lower(FullPath(src)) == Lower(Join(here, L"packs.json")) ? L"the file beside the setup"
                                                                                     : L"the file " + LeafName(FullPath(src));
                if (!*stop) r->choices = BuildChoices(r->list.ok ? &r->list : nullptr, packs, here, target, stop.get());
            }
        } catch (...) {
            r->state = 2;
            r->list.brief = r->list.error = "an unexpected error";
        }
        if (*stop || !PostMessageW(h, WM_APP_LIST, (WPARAM)run, (LPARAM)r)) delete r;
    });
}

// "Go on without art": the read is stopped, and what it may have posted already is passed over (WM_APP_LIST).
void SkipList(App& a) {
    if (a.list_state != 0 || !a.scanned || a.args.launcher) return;
    *a.list_cancel = true;
    AbortNet(a.list_cancel.get());
    a.list_cancel = std::make_shared<std::atomic<bool>>(false);
    ++a.list_run;
    a.list_state = 3;
    a.list_skipped = true;
    Log("list: not waited for: the player goes on without it");
}

// The ticks a list gives by default: every listed pack that is not optional and not installed already; a pack beside
// the setup that the list does not name stays unticked.
std::vector<bool> DefaultOn(const std::vector<Choice>& cs) {
    std::vector<bool> on(cs.size(), false);
    for (size_t i = 0; i < cs.size(); ++i) on[i] = cs[i].listed && !cs[i].optional && !cs[i].absent && cs[i].state != Choice::Installed;
    return on;
}

// The switches by default: off (Standard, no 8k ground), unless the install here has them already: an update keeps
// what is installed (full stays full; the ultra ground, once there, stays).
void DefaultSwitches(App& a) {
    a.full_textures = false;
    a.ultra_ground = false;
    for (auto& c : a.choices) {
        if (c.group.empty() && c.textures == "full") a.full_textures = true;
        if (c.group == "ultra" && c.state != Choice::New) a.ultra_ground = true;
    }
}

// ---- The launcher's acts ------------------------------------------------------------------------------------------

const wchar_t kUndoneText[] = L"The last change stopped half way. It was undone: everything is as it was before.";

// The launcher's look at its install, on a worker: what an interrupted run left put right first, then the versions, the
// parts, the notes and the player's game files.
void StartLook(App& a) {
    if (a.scan_thread.joinable()) a.scan_thread.join();
    HWND h = a.hwnd;
    const std::wstring target = a.target;
    a.scan_thread = std::thread([h, target, asked = a.args.ask] {
        auto* s = new ScanResult;
        try {
            s->tidied = TidyFolder(target);
            FilesAsk ask = asked;
            if (s->tidied == Tidied::RolledBack) {  // (install.cfg may have been away when the choice was read)
                ask = InstalledFiles(target);
                if (ask.faf.empty()) ask.faf = DefaultFafFolder();
            }
            InstalledVersion(target, s->here);
            s->has_kept = KeptVersion(target, s->kept, s->kept_why);
            if (s->has_kept)
                for (auto& [n, title] : PartsAhead(target, s->kept.program))
                    if (n.size() < 3 || n.substr(n.size() - 3) != "-hd") s->back_takes += (s->back_takes.empty() ? L"" : L", ") + Widen(title);
            s->parts = InstalledParts(target);
            s->news = ReadNews(Join(target, L"data\\lua\\whatsnew.lua"));
            s->faf = CheckFiles(ask);
        } catch (...) {
            Log("launcher: an exception while looking at the install");
        }
        if (!PostMessageW(h, WM_APP_SCANNED, 0, (LPARAM)s)) delete s;
    });
}

// What the run's page lists, and the run itself on its worker.
void StartAct(App& a, const Act& act, const std::wstring& title, const std::wstring& sub, const std::string& done) {
    if (a.running) return;
    a.said.clear();
    a.sure = kIdNone;
    const Plan p = PlanAct(act, a.list_state == 1 ? &a.list : nullptr, a.choices, a.here);
    if (!p.error.empty()) {
        a.said = a.list_state == 0 ? "The list of parts is still being read: try again in a moment." : p.error;
        a.said_bad = a.list_state != 0;
        return;
    }
    a.prog = std::make_unique<Progress>();
    a.running = true;
    a.have_result = false;
    a.speed = 0, a.speed_t = a.now, a.speed_bytes = 0;
    a.job = title, a.job_sub = sub, a.job_done = done, a.job_page = a.page;
    a.checking = false;
    a.core_run = p.program;
    a.payload = act.kind == Act::GoBack ? a.kept : Payload{};
    if (p.program) {
        a.payload.present = true;
        a.payload.bytes = CoreDownload(a.list.core, a.here);
        a.payload.count = a.list.core.files.size();
    }
    a.chosen.clear();
    for (size_t i : p.order) a.chosen.push_back(a.choices[i]);
    SettleSizes(a.chosen);
    HWND h = a.hwnd;
    Progress* pr = a.prog.get();
    a.worker = std::thread([h, pr, act, target = a.target, list = a.list, choices = a.choices] {
        InstallResult* r = new InstallResult;
        try {
            *r = RunAct(act, target, &list, choices, InstallOptions{}, *pr);
        } catch (const std::exception& e) {
            r->code = kExitFailed, r->restored = false;
            r->error = std::string("An unexpected error stopped it (") + e.what() + "); see the log.";
        } catch (...) {
            r->code = kExitFailed, r->restored = false;
            r->error = "An unexpected error stopped it; see the log.";
        }
        PostMessageW(h, WM_APP_FINISHED, 0, (LPARAM)r);
    });
    Go(a, Page::Installing);
}

void StartCheck(App& a) {
    if (a.running) return;
    a.said.clear();
    a.sure = kIdNone;
    a.prog = std::make_unique<Progress>();
    a.running = a.checking = true;
    a.core_run = false;
    a.payload = Payload{};
    a.chosen.clear();
    a.speed = 0, a.speed_t = a.now, a.speed_bytes = 0;
    a.job = L"Checking the files", a.job_sub = L"nothing is changed", a.job_page = Page::Help;
    HWND h = a.hwnd;
    Progress* pr = a.prog.get();
    a.worker = std::thread([h, pr, target = a.target] {
        Damage* r = new Damage;
        try { *r = CheckInstall(target, *pr); } catch (...) { r->cancelled = true; Log("check: an unexpected error"); }
        PostMessageW(h, WM_APP_FINISHED, 2, (LPARAM)r);
    });
    Go(a, Page::Installing);
}

// Starts a program of the install; its process and number when it runs.
bool StartProgram(App& a, const std::wstring& exe, const std::wstring& args, PROCESS_INFORMATION& pi) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    std::wstring cmd = L"\"" + exe + L"\"" + args;
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, a.target.c_str(), &si, &pi)) return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    return true;
}

// The game just started: the launcher closes once the game's window shows; a game that ends before that is said.
void WatchGame(App& a) {
    if (!a.game) return;
    struct Look { DWORD pid; bool shows; } look{a.game_pid, false};
    EnumWindows([](HWND w, LPARAM l) -> BOOL {
        auto* k = (Look*)l;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        if (pid == k->pid && IsWindowVisible(w)) k->shows = true;
        return !k->shows;
    }, (LPARAM)&look);
    if (WaitForSingleObject(a.game, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(a.game, &code);
        CloseHandle(a.game);
        a.game = nullptr;
        if (code == 0) { DestroyWindow(a.hwnd); return; }
        char b[160];
        snprintf(b, sizeof b, "The game ended before it opened (0x%lx). Help > Check the files may find why.", (unsigned long)code);
        a.said = b;
        a.said_bad = true;
        Log("launcher: %s", b);
    } else if (look.shows || a.now - a.game_t0 > 60) {
        CloseHandle(a.game);
        a.game = nullptr;
        DestroyWindow(a.hwnd);
    }
}

// One argument of a command line, as Windows' own rules take it apart again (quotes, and backslashes before one).
std::wstring Quoted(const std::wstring& arg) {
    std::wstring r = L" \"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'"') r.append(slashes + 1, L'\\');
        slashes = c == L'\\' ? slashes + 1 : 0;
        r += c;
    }
    r.append(slashes, L'\\');
    return r + L"\"";
}

// What the launcher does once a run has ended. After its own file was replaced, the new one takes over.
void ActEnded(App& a) {
    a.job.clear();
    a.damage_known = false;
    if (a.result.cancelled) {
        a.said = a.result.parts_kept_in.empty() ? "Cancelled: nothing was changed." : "Cancelled: nothing was changed. What was downloaded is kept for the next time.";
        a.said_bad = false;
    } else if (a.result.code != kExitOk) {
        StartLook(a);  // (it also puts back what the run could not)
        Go(a, Page::Done);
        return;
    } else {
        a.said = a.job_done;
        if (!a.result.kept_version.empty()) a.said += " The version of " + Narrow(LongDate(a.result.kept_version)) + " is kept: Help > Go back.";
        if (!a.result.not_kept.empty()) a.said += " The version before is not kept: " + a.result.not_kept + ".";
        if (!a.result.left_out.empty()) a.said += " " + a.result.left_out;
        if (a.result.foreign_replaced) a.said += " " + std::to_string(a.result.foreign_replaced) + " of your own files are now in \"your files\".";
        a.said_bad = false;
        if (a.result.launcher_changed && !a.close_after) {
            std::wstring args = L" /after=" + std::to_wstring(GetCurrentProcessId()) + Quoted(L"/said=" + Widen(a.said)) + Quoted(L"/settings=" + a.args.settings);
            if (!a.args.list.empty()) args += Quoted(L"/list=" + a.args.list);
            PROCESS_INFORMATION pi{};
            if (StartProgram(a, Join(a.target, kLauncherName), args, pi)) {
                CloseHandle(pi.hProcess);
                DestroyWindow(a.hwnd);
                return;
            }
            Log("launcher: the new launcher could not be started (error %lu)", GetLastError());
        }
    }
    a.args.ask = InstalledFiles(a.target);
    if (a.args.ask.faf.empty()) a.args.ask.faf = DefaultFafFolder();
    a.offer = Offer{};  // (what is installed has changed: the list is asked again)
    StartLook(a);
    Go(a, a.job_page);
}

void OpenFolder(App& a, const std::wstring& folder) {
    if (!IsDir(folder)) { a.said = Narrow(folder) + " is not there yet: the game makes it when it first needs it."; a.said_bad = false; Go(a, Page::Home); return; }
    // (the closing backslash: a folder, never a program of the same name beside it)
    const std::wstring dir = folder.back() == L'\\' ? folder : folder + L"\\";
    SHELLEXECUTEINFOW e{};
    e.cbSize = sizeof e;
    e.fMask = SEE_MASK_NOASYNC;  // (done when it returns: this program may end right after it)
    e.hwnd = a.hwnd;
    e.lpVerb = L"open";
    e.lpFile = dir.c_str();
    e.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&e);
}

// A click on one of the launcher's own buttons; false: not one of them.
bool LauncherCommand(App& a, int id) {
    const int was_sure = a.sure;
    a.sure = kIdNone;
    if (id >= kIdPartDo && id < kIdPartDo + (int)a.choices.size()) {
        const Choice& c = a.choices[id - kIdPartDo];
        const std::string name = Narrow(c.title);
        Act act;
        act.names = {c.name};
        if (c.state == Choice::Installed || !c.listed) {
            // (a second click: a part is a download of up to gigabytes to have again)
            if (was_sure != id) { a.sure = id; return true; }
            act.kind = Act::Remove;
            StartAct(a, act, L"Taking away " + c.title, L"The game's own look comes back in its place.", name + " was taken away.");
        } else {
            act.kind = Act::Add;
            StartAct(a, act, (c.state == Choice::New ? L"Adding " : L"Updating ") + c.title, L"", name + (c.state == Choice::New ? " was added." : " was updated."));
        }
        return true;
    }
    switch (id) {
        case kIdNavPlay: Go(a, Page::Home); return true;
        case kIdNavParts: case kIdNewPart: Go(a, Page::Parts); return true;
        case kIdNavNews: case kIdNewsLink: Go(a, Page::News); return true;
        case kIdNavHelp: Go(a, Page::Help); return true;
        case kIdPlay: {
            PROCESS_INFORMATION pi{};
            // (a mix of two versions is not started: once more to put it right first)
            if (a.unfinished) { StartLook(a); return true; }
            a.said.clear();
            if (StartProgram(a, Join(a.target, L"FA Remastered.exe"), L"", pi)) {
                a.game = pi.hProcess, a.game_pid = pi.dwProcessId, a.game_t0 = a.now;
            } else {
                a.said = "The game could not be started (error " + std::to_string(GetLastError()) + "). Help > Check the files may find why.";
                a.said_bad = true;
            }
            return true;
        }
        case kIdUpdate: {
            Act act;
            StartAct(a, act, a.offer.program ? L"Updating FA Remastered" : L"Updating the parts",
                     a.offer.program ? L"to the version of " + LongDate(a.list.core.date) : L"",
                     a.offer.program ? "Updated to the version of " + Narrow(LongDate(a.list.core.date)) + "." : "The parts are up to date.");
            return true;
        }
        case kIdPartFull: {
            Act act;
            uint64_t dl = 0;
            act.kind = Act::Add;
            act.names = FullTexturesLeft(a, dl);
            StartAct(a, act, L"Adding the full textures", L"", "The full textures were added.");
            return true;
        }
        case kIdCheckFiles: StartCheck(a); return true;
        case kIdRepair: {
            Act act;
            act.kind = Act::Repair;
            act.damage = a.damage;
            // (they come with a newer version than the one here: that is an update, and asked for a second time)
            if (!a.damage.program.empty() && a.list.core.commit != a.here.commit) {
                if (was_sure != id) { a.sure = id; return true; }
                StartAct(a, act, L"Updating FA Remastered", L"to the version of " + LongDate(a.list.core.date), "Updated to the version of " + Narrow(LongDate(a.list.core.date)) + ".");
                return true;
            }
            StartAct(a, act, L"Putting the files right", L"", "The files were put right.");
            return true;
        }
        case kIdGoBack: {
            if (was_sure != id) { a.sure = id; return true; }
            Act act;
            act.kind = Act::GoBack;
            StartAct(a, act, L"Going back", L"to the version of " + LongDate(a.kept.date), "This is the version of " + Narrow(LongDate(a.kept.date)) + " again.");
            return true;
        }
        case kIdProblem: ShellExecuteW(a.hwnd, L"open", kProblemPage, nullptr, nullptr, SW_SHOWNORMAL); return true;
        case kIdProject: ShellExecuteW(a.hwnd, L"open", kProjectPage, nullptr, nullptr, SW_SHOWNORMAL); return true;
        case kIdOpenReplays: OpenFolder(a, Join(a.args.settings, L"replays")); return true;
        case kIdOpenSaves: OpenFolder(a, Join(a.args.settings, L"savegames")); return true;
        case kIdOpenShots: OpenFolder(a, Join(a.args.settings, L"screenshots")); return true;
        case kIdOpenSettings: OpenFolder(a, a.args.settings); return true;
        case kIdOpenInstall: OpenFolder(a, a.target); return true;
        case kIdLookToggle:
            if (SetLooksForUpdates(a.args.settings, !a.look_on)) a.look_on = !a.look_on;
            return true;
        case kIdToOptions: Go(a, a.job_page); return true;
        default: return false;
    }
}

// A Cancel: the flag the worker reads, and the request it may wait on closed at once (net.h AbortNet), so that a
// Cancel never waits for a network timeout.
void CancelRun(App& a) {
    if (!a.prog || a.args.uninstall) return;
    a.prog->cancel = true;
    AbortNet(&a.prog->cancel);
}

void CloseApp(App& a) {
    // (a list being read stops at once)
    *a.list_cancel = true;
    AbortNet(a.list_cancel.get());
    if (a.running) {
        // Closing during an install cancels it; the window closes once the rollback is done.
        CancelRun(a);
        a.close_after = true;
        return;
    }
    DestroyWindow(a.hwnd);
}

void Command(App& a, int id) {
    if (a.args.launcher && LauncherCommand(a, id)) return;
    if (id >= kIdPack && id < kIdPack + (int)a.choices.size()) {
        size_t i = id - kIdPack;
        a.on.resize(a.choices.size(), false);
        a.on[i] = !a.on[i];
        a.notice.clear();
        return;
    }
    if (id == kIdListSkip) { SkipList(a); return; }
    if (id == kIdListRetry) {
        // (what the files beside the setup offered goes with their list: "Go on without art" means none of it)
        a.choices.clear();
        a.on.clear();
        a.list = PackList();
        StartList(a);
        return;
    }
    switch (id) {
        case kIdClose: case kIdDoneClose: case kIdKeep: case kIdUninstallClose: CloseApp(a); break;
        case kIdInstall: Go(a, Page::Checks); break;
        case kIdWhat: a.unfolded = !a.unfolded; break;
        case kIdBack: Go(a, a.page == Page::Options ? Page::Checks : Page::Welcome); break;
        case kIdContinue:
            if (a.faf.AllOk() && !a.faf_busy) { SetTarget(a, a.target); Go(a, Page::Options); }
            break;
        case kIdChooseFaf: {
            std::wstring f;
            if (PickFolder(a.hwnd, a.args.ask.faf, L"Choose FAF's folder (the one with bin\\init_faf.lua)", f)) { a.args.ask.faf = f; a.args.ask_given = true; StartFafCheck(a); }
            break;
        }
        case kIdChooseGame: {
            std::wstring f;
            if (PickFolder(a.hwnd, a.faf.game, L"Choose Forged Alliance's folder (the one with gamedata)", f)) { a.args.ask.game = f; a.args.ask_given = true; StartFafCheck(a); }
            break;
        }
        case kIdWithFaf: a.args.ask.files = Files::Faf; a.args.ask_given = true; StartFafCheck(a); break;
        case kIdWithoutFaf: a.args.ask.files = Files::Plain; a.args.ask_given = true; StartFafCheck(a); break;
        case kIdGetFaf: ShellExecuteW(a.hwnd, L"open", L"https://www.faforever.com", nullptr, nullptr, SW_SHOWNORMAL); break;
        case kIdRecheck: StartFafCheck(a); break;
        case kIdBrowse: {
            std::wstring f;
            if (PickFolder(a.hwnd, a.target, L"Choose where to install FA Remastered", f)) {
                // A folder that is not ours and not named for us gets "FA Remastered" inside it, so that the program's
                // files never spill into a folder such as Documents.
                TargetState s = LookAtTarget(f);
                if (!s.ours && !s.needs_recovery && Lower(LeafName(FullPath(f))) != L"fa remastered") f = Join(f, L"FA Remastered");
                a.notice.clear();
                SetTarget(a, f);
                // (an install lies there, and nothing was chosen in this window: it keeps the files it was made with,
                // and the checks page shows them, as they may not be there any more)
                if (FilesAsk was = InstalledFiles(a.target); !a.args.ask_given && was.files != Files::Auto) {
                    if (was.faf.empty()) was.faf = DefaultFafFolder();
                    if (was != a.args.ask) {
                        const bool other = (was.files == Files::Plain) != a.faf.plain;
                        a.args.ask = was;
                        StartFafCheck(a);
                        if (other) a.notice = was.files == Files::Plain ? "The install in this folder plays without FAF: that is kept. To change it, go back to the checks."
                                                                        : "The install in this folder plays with FAF: that is kept. To change it, go back to the checks.";
                    }
                }
            }
            break;
        }
        case kIdFull: a.full_textures = !a.full_textures; a.notice.clear(); break;
        case kIdUltra: a.ultra_ground = !a.ultra_ground; a.notice.clear(); break;
        case kIdDesktop: a.desktop = !a.desktop; break;
        case kIdStartMenu: a.start_menu = !a.start_menu; break;
        case kIdInstallNow:
            if (a.CanInstall() && !a.running) { a.notice.clear(); StartWork(a); }
            break;
        case kIdCancel:
            CancelRun(a);
            break;
        case kIdStart: {
            std::wstring exe = Join(a.target, L"FA Remastered.exe");
            STARTUPINFOW si{};
            si.cb = sizeof si;
            PROCESS_INFORMATION pi{};
            std::wstring cmd = L"\"" + exe + L"\"";
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, a.target.c_str(), &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                DestroyWindow(a.hwnd);
            } else {
                a.start_problem = "FA Remastered.exe could not be started (error " + std::to_string(GetLastError()) + ").";
            }
            break;
        }
        case kIdToOptions: SetTarget(a, a.target); Go(a, Page::Options); break;
        case kIdRemoveSettings: a.remove_settings = !a.remove_settings; break;
        case kIdRemove: if (!a.running) StartWork(a); break;
        // (after a removal: this program ends as well, or its file could not be deleted)
        case kIdOpenInstall: OpenFolder(a, a.target); CloseApp(a); break;
        default: break;
    }
}

// The primary action of the current page, for the Enter key.
int PrimaryOf(const App& a) {
    switch (a.page) {
        case Page::Welcome: return kIdInstall;
        case Page::Checks: return kIdContinue;
        case Page::Options: return kIdInstallNow;
        case Page::Done: return a.args.uninstall ? kIdUninstallClose : a.result.code == kExitOk ? kIdStart : kIdToOptions;
        // (Page::Uninstall: none; removing takes a click)
        case Page::Home: return kIdPlay;
        default: return kIdNone;
    }
}

int HitTest(const App& a, float x, float y) {
    for (auto it = a.hits.rbegin(); it != a.hits.rend(); ++it)
        if (x >= it->second.left && x < it->second.right && y >= it->second.top && y < it->second.bottom) return it->first;
    return kIdNone;
}

// The scale the window is drawn at: the monitor's, or as much of it as the work area has room for (960 x 600 at 200 %
// is higher than a 1920 x 1080 screen without its taskbar).
UINT FitDpi(UINT dpi, const RECT& work) {
    const LONG w = work.right - work.left, h = work.bottom - work.top;
    if (w <= 0 || h <= 0) return dpi;
    return std::max<UINT>(48, std::min(dpi, (UINT)std::min(w * 96 / (LONG)kW, h * 96 / (LONG)kH)));
}
RECT WorkArea(HMONITOR mon) {
    MONITORINFO mi{sizeof mi};
    return GetMonitorInfoW(mon, &mi) ? mi.rcWork : RECT{};
}

// ---- The window --------------------------------------------------------------------------------------------------

struct Window {
    App app;
    Res res;
    ID2D1HwndRenderTarget* rt = nullptr;
    TargetRes tr;
    UINT dpi = 96;
    double last = 0;
    bool first_frame_logged = false;
    bool tracking = false;
    bool enter_held = false;
    bool moving = false;  // the player drags the window

    bool refit = false;   // the screen changed while the window was minimised

    // The window's size for the monitor it is on, now, all of it on the screen when it changes; `look`: also when the
    // title strip is out of reach (a window the player put partly off the screen stays there otherwise).
    void Fit(bool look) {
        const HWND h = app.hwnd;
        const RECT area = WorkArea(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST));
        RECT r;
        if (!h || area.right <= area.left || !GetWindowRect(h, &r)) return;
        if (IsIconic(h)) { refit = true; return; }
        const UINT d = FitDpi(GetDpiForWindow(h), area);
        const bool reach = r.top >= area.top - 8 && r.top + 40 <= area.bottom && r.right - 100 > area.left && r.left + 100 < area.right;
        if (d == dpi && (!look || reach)) return;
        dpi = d;
        const int cw = MulDiv((int)kW, dpi, 96), ch = MulDiv((int)kH, dpi, 96);
        const int x = std::max<int>(area.left, std::min<int>(area.right - cw, r.left + (r.right - r.left - cw) / 2));
        const int y = std::max<int>(area.top, std::min<int>(area.bottom - ch, r.top));
        SetWindowPos(h, nullptr, x, y, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
        if (rt) rt->SetDpi((float)dpi, (float)dpi);
    }

    float ToDip(int px) const { return px * 96.f / dpi; }

    bool MakeTarget() {
        RECT rc;
        GetClientRect(app.hwnd, &rc);
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), (float)dpi, (float)dpi);
        if (FAILED(res.d2d->CreateHwndRenderTarget(p, D2D1::HwndRenderTargetProperties(app.hwnd, D2D1::SizeU(rc.right, rc.bottom)), &rt))) return false;
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        return tr.Make(rt, res.photo);
    }
    void DropTarget() {
        tr.Release();
        if (rt) rt->Release();
        rt = nullptr;
    }

    void Frame() {
        if (!rt && !MakeTarget()) return;
        double t = Now();
        app.dt = last ? std::min(0.1, t - last) : 0.0;
        last = t;
        app.now = t;
        UpdateSpeed();
        if (app.game) {
            WatchGame(app);
            if (!IsWindow(app.hwnd)) return;
        }
        if (!rt) return;
        rt->BeginDraw();
        DrawApp(rt, tr, res, app, false);
        HRESULT hr = rt->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) DropTarget();
        if (!first_frame_logged) {
            first_frame_logged = true;
            Log("timing: first frame presented %.1f ms after the process started", MsSinceProcessStart());
        }
    }

    void UpdateSpeed() {
        if (!app.prog || !app.running) return;
        double span = app.now - app.speed_t;
        if (span < 0.25) return;
        int dls = app.prog->dl_state.load();
        bool dl = dls == 1 || dls == 2;
        if (dl != app.speed_dl) { app.speed = 0; app.speed_bytes = dl ? app.prog->dl_done.load() : app.prog->done.load(); app.speed_dl = dl; }
        uint64_t b = dl ? app.prog->dl_done.load() : app.prog->done.load();
        double s = (double)(b - std::min(b, app.speed_bytes)) / span;
        app.speed = app.speed > 0 ? app.speed * 0.6 + s * 0.4 : s;
        app.speed_bytes = b;
        app.speed_t = app.now;
    }

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        Window* self = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (m == WM_NCCREATE) {
            self = (Window*)((CREATESTRUCTW*)l)->lpCreateParams;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
            self->app.hwnd = h;
        }
        if (!self) return DefWindowProcW(h, m, w, l);
        return self->Handle(h, m, w, l);
    }

    LRESULT Handle(HWND h, UINT m, WPARAM w, LPARAM l) {
        App& a = app;
        switch (m) {
            case WM_NCCALCSIZE:
                // The whole window is client area: no system frame is drawn, the shadow stays (DwmExtendFrame below).
                if (w) return 0;
                break;
            case WM_NCHITTEST: {
                POINT pt{(short)LOWORD(l), (short)HIWORD(l)};
                ScreenToClient(h, &pt);
                float x = ToDip(pt.x), y = ToDip(pt.y);
                if (y < 40 && x < kW - 48) return HTCAPTION;  // drag by the title strip
                return HTCLIENT;
            }
            case WM_ERASEBKGND: return 1;
            case WM_GETMINMAXINFO: {
                // One size only (960 x 600 at the window's scale): neither dragging nor snapping can stretch it.
                MINMAXINFO* mm = (MINMAXINFO*)l;
                LONG cw = MulDiv((int)kW, dpi, 96), ch = MulDiv((int)kH, dpi, 96);
                mm->ptMinTrackSize = mm->ptMaxTrackSize = mm->ptMaxSize = POINT{cw, ch};
                return 0;
            }
            case WM_SYSCOMMAND:
                if ((w & 0xFFF0) == SC_MAXIMIZE || (w & 0xFFF0) == SC_SIZE) return 0;
                break;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                BeginPaint(h, &ps);
                EndPaint(h, &ps);
                Frame();
                return 0;
            }
            case WM_SIZE:
                if (rt) rt->Resize(D2D1::SizeU(LOWORD(l), HIWORD(l)));
                if (w == SIZE_RESTORED && refit) { refit = false; Fit(true); }
                return 0;
            case WM_ENTERSIZEMOVE: moving = true; break;
            case WM_EXITSIZEMOVE: moving = false; Fit(false); break;  // (another monitor of the same scale may have less room)
            case WM_DISPLAYCHANGE: Fit(true); break;
            case WM_SETTINGCHANGE:
                if (w == SPI_SETWORKAREA) Fit(true);
                break;
            case WM_DPICHANGED: {
                if (!moving) { Fit(true); return 0; }
                const RECT* r = (RECT*)l;
                dpi = FitDpi(HIWORD(w), WorkArea(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST)));
                const int cw = MulDiv((int)kW, dpi, 96), ch = MulDiv((int)kH, dpi, 96);
                SetWindowPos(h, nullptr, r->left + (r->right - r->left - cw) / 2, r->top, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
                if (rt) rt->SetDpi((float)dpi, (float)dpi);
                return 0;
            }
            case WM_MOUSEMOVE: {
                if (!tracking) {
                    TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
                    TrackMouseEvent(&t);
                    tracking = true;
                }
                a.hover = HitTest(a, ToDip((short)LOWORD(l)), ToDip((short)HIWORD(l)));
                return 0;
            }
            case WM_MOUSEWHEEL: {
                // The wheel scrolls the pack list when the pointer is over it (a notch: one row).
                POINT pt{(short)LOWORD(l), (short)HIWORD(l)};
                ScreenToClient(h, &pt);
                float x = ToDip(pt.x), y = ToDip(pt.y);
                const D2D1_RECT_F& v = a.pack_view;
                if (a.page == Page::Options && x >= v.left && x < v.right + 12 && y >= v.top && y < v.bottom) {
                    a.pack_scroll -= (short)HIWORD(w) / 120.f * kPackRow;
                    a.pack_scroll = std::min(std::max(a.pack_scroll, 0.f), PackScrollMax(a));
                }
                // (the done page's list of what was installed: a notch, one row; clamped when drawn)
                const D2D1_RECT_F& dv = a.done_view;
                if (a.page == Page::Parts) a.part_scroll -= (short)HIWORD(w) / 120.f * kPartRow;  // (clamped when drawn)
                if (a.page == Page::News) a.news_scroll = std::min(std::max(0.f, a.news_scroll - (short)HIWORD(w) / 120.f * 60), a.news_most);
                if (a.page == Page::Done && x >= dv.left && x < dv.right + 20 && y >= dv.top && y < dv.bottom)
                    a.done_first = std::max(0, a.done_first - (short)HIWORD(w) / 120);
                return 0;
            }
            case WM_MOUSELEAVE:
                tracking = false;
                a.hover = kIdNone;
                return 0;
            case WM_SETCURSOR:
                if (LOWORD(l) == HTCLIENT) {
                    SetCursor(LoadCursorW(nullptr, a.hover != kIdNone ? IDC_HAND : IDC_ARROW));
                    return TRUE;
                }
                break;
            case WM_LBUTTONDOWN:
                a.hover = HitTest(a, ToDip((short)LOWORD(l)), ToDip((short)HIWORD(l)));
                a.press = a.hover;
                SetCapture(h);
                return 0;
            case WM_LBUTTONUP: {
                ReleaseCapture();
                int id = HitTest(a, ToDip((short)LOWORD(l)), ToDip((short)HIWORD(l)));
                int pressed = a.press;
                a.press = kIdNone;
                if (id != kIdNone && id == pressed) Command(a, id);
                return 0;
            }
            case WM_SETFOCUS:
                // (the Enter that opened this window in Explorer, still held down, is not an answer to its first page)
                enter_held = GetAsyncKeyState(VK_RETURN) < 0;
                break;
            case WM_KEYUP:
                if (w == VK_RETURN) enter_held = false;
                return 0;
            case WM_KEYDOWN:
                if (l & (1 << 30)) return 0;  // (a key held down counts once)
                if (w == VK_RETURN) {
                    if (enter_held) return 0;
                    int id = PrimaryOf(a);
                    for (auto& hit : a.hits) if (hit.first == id) { Command(a, id); break; }
                } else if (w == VK_ESCAPE) {
                    if (a.running && a.prog) CancelRun(a);
                    else if (a.page == Page::Checks || a.page == Page::Options) Command(a, kIdBack);
                    else if (a.args.launcher && a.page != Page::Home) Go(a, Page::Home);
                    else CloseApp(a);
                }
                return 0;
            case WM_CLOSE: CloseApp(a); return 0;
            case WM_QUERYENDSESSION: {
                // Windows is asked to wait only while files are put in place or put back (the commit, its rollback, the
                // last steps): seconds, and the journal would put things right after a forced end anyway. A download
                // or the writing before the commit is cancelled cleanly instead (the parts fetched so far are kept),
                // and Windows goes on.
                if (!a.running || !a.prog) return TRUE;
                const int ph = a.prog->phase.load();
                const int dls = a.prog->dl_state.load();
                const bool downloading = dls == 1 || dls == 2;
                if (!a.args.uninstall && (downloading || ph <= 1)) {
                    CancelRun(a);
                    for (int i = 0; i < 100 && a.prog->phase.load() != 5; ++i) Sleep(50);  // (at most 5 s for the cancel to land)
                    Log("shut-down: the run was cancelled for it (%s)", downloading ? "a download, its parts kept" : "before the commit");
                    return TRUE;
                }
                a.shutdown = true;
                ShutdownBlockReasonCreate(h, a.args.uninstall ? L"FA Remastered is being removed; it finishes in a moment." : L"FA Remastered is being installed; it finishes in a moment.");
                return FALSE;
            }
            case WM_DESTROY: PostQuitMessage(0); return 0;
            case WM_APP_SCANNED: {
                std::unique_ptr<ScanResult> s((ScanResult*)l);
                if (a.args.launcher) {
                    const bool first = !a.scanned;
                    a.here = std::move(s->here);
                    a.kept = std::move(s->kept);
                    a.has_kept = s->has_kept;
                    a.back_takes = s->back_takes;
                    a.kept_why = s->kept_why;
                    a.news = std::move(s->news);
                    if (!a.faf_busy) { a.faf = std::move(s->faf); a.faf_time = Now(); }
                    // (what was undone took this very program with it: the one that is back takes over. None is back where a
                    // first install had stopped at its last step)
                    // (not while a run goes on that was begun meanwhile: the look after it comes here again)
                    if (SelfMoved() && !a.running) {
                        PROCESS_INFORMATION pi{};
                        std::wstring args = L" /after=" + std::to_wstring(GetCurrentProcessId()) + Quoted(std::wstring(L"/said=") + (s->tidied == Tidied::Failed ? L"" : kUndoneText)) + Quoted(L"/settings=" + a.args.settings);
                        if (!a.args.list.empty()) args += Quoted(L"/list=" + a.args.list);
                        if (StartProgram(a, Join(a.target, kLauncherName), args, pi)) {
                            CloseHandle(pi.hProcess);
                            DestroyWindow(h);
                            return 0;
                        }
                    }
                    if (s->tidied == Tidied::RolledBack && !a.running && !LookAtPath(Join(a.target, L"setup.json")).exists) {
                        MessageBoxW(h, L"This install had stopped half way and was taken away again.\nPlease run the setup once more.",
                                    L"FA Remastered", MB_OK | MB_ICONINFORMATION);
                        DestroyWindow(h);
                        return 0;
                    }
                    if (s->tidied == Tidied::RolledBack) a.args.ask = s->faf.asked;
                    const bool was = a.unfinished;
                    a.unfinished = s->tidied == Tidied::Failed;
                    if (a.choice_waits && !a.unfinished) a.choice_waits = false, StartFafCheck(a);
                    if (a.unfinished) {
                        a.said_bad = true;
                        a.said = "The last change stopped half way and could not be undone yet. Close the game if it runs, then press Play once more.";
                    } else if (s->tidied == Tidied::RolledBack && (was || (first && a.said.empty()))) {
                        a.said_bad = false;
                        a.said = Narrow(kUndoneText);
                    }
                    a.scanned = true;
                    if (first || a.list_state != 1) a.choices = std::move(s->parts);
                    Log("launcher: the version of %s (%s), %zu part(s)%s", a.here.date.c_str(), a.here.commit.c_str(), a.choices.size(),
                        a.has_kept ? ("; kept: " + a.kept.date).c_str() : "");
                    // (after a run the list is asked again: what is installed has changed)
                    if (a.look_on || a.list_state == 1) StartList(a);
                    else a.list_state = 3;
                    return 0;
                }
                a.payload = std::move(s->payload);
                // (a choice made on the checks page before the scan's own look ended counts, not the older look)
                if (!a.faf_busy && s->faf.asked == a.args.ask) { a.faf = std::move(s->faf); a.faf_time = Now(); }
                else if (!a.faf_busy && a.faf.asked != a.args.ask) StartFafCheck(a);
                a.packs = std::move(s->packs);
                a.scanned = true;
                // Until the list is read, the packs beside the setup (unticked: no list names them yet); the list is
                // read on a worker, and the page shows "Reading the list of art packs...".
                a.choices = BuildChoices(nullptr, a.packs, Parent(ExePath()), a.target);
                a.on.assign(a.choices.size(), false);
                SetTarget(a, a.target);
                StartList(a);
                Log("scan: payload %s (%s), FAF %s, %zu pack(s)", a.payload.present ? "present" : "absent", a.payload.problem.c_str(),
                    a.faf.AllOk() ? "ok" : a.faf.problem.c_str(), a.packs.size());
                return 0;
            }
            case WM_APP_LIST: {
                std::unique_ptr<ListResult> r((ListResult*)l);
                if ((int)w != a.list_run) return 0;
                a.list = std::move(r->list);
                a.list_state = r->state;
                a.list_error = a.list.error;
                a.list_from = r->from;
                a.choices = std::move(r->choices);
                if (a.args.launcher) {
                    a.offer = LookForUpdate(a.list, a.choices, a.here);
                    a.sure = kIdNone;
                    Log("launcher: list %s; %s", a.list_state == 1 ? "read" : a.list_error.c_str(),
                        !a.offer.Any() ? "nothing newer" : ("newer: " + std::string(a.offer.program ? "the program, " : "") + std::to_string(a.offer.parts.size()) + " part(s), about " + HumanBytes(a.offer.download)).c_str());
                    return 0;
                }
                RefreshChoices(a.choices, Parent(ExePath()), a.target);
                a.on = DefaultOn(a.choices);
                DefaultSwitches(a);
                a.pack_scroll = 0;
                Log("list: %s%s", a.list_state == 1 ? "read from " : a.list_state == 3 ? "none (offline)" : "could not be read: ",
                    a.list_state == 1 ? Narrow(a.list_from).c_str() : a.list_error.c_str());
                if (a.list.beside) for (auto& m : MissingFiles(a.choices)) Log("not beside the setup: %s", m.c_str());
                return 0;
            }
            case WM_APP_FAF: {
                std::unique_ptr<FafCheck> f((FafCheck*)l);
                a.faf = *f;
                a.faf_busy = false;
                a.faf_time = Now();
                // (a folder or a kind of files chosen while this check ran is checked now)
                if (f->asked != a.args.ask) StartFafCheck(a);
                // (the launcher's switch: written into the install once the files it asks for are found; until then the
                // install plays as before)
                else if (a.args.launcher) {
                    if (a.unfinished) a.choice_waits = true, StartLook(a);  // (the files have to be in order first: the look tries that again)
                    else if (a.faf.AllOk() && !a.running)
                        if (std::string why = WriteFilesChoice(a.target, a.faf); !why.empty()) a.said = why, a.said_bad = true;
                }
                // (the files of an install found by Browse are not there: the checks page says so and offers the other)
                else if (a.page == Page::Options && !a.faf.AllOk()) Go(a, Page::Checks);
                return 0;
            }
            case WM_APP_FINISHED: {
                if (a.worker.joinable()) a.worker.join();
                a.running = false;
                if (w == 2) {
                    std::unique_ptr<Damage> r((Damage*)l);
                    a.damage = *r;
                    a.damage_known = !a.damage.cancelled;
                    a.job.clear();
                    a.checking = false;
                    Go(a, Page::Help);
                } else if (w == 1) {
                    std::unique_ptr<UninstallResult> r((UninstallResult*)l);
                    a.uresult = *r;
                    a.uninstall_done = true;
                    Go(a, Page::Done);
                } else {
                    std::unique_ptr<InstallResult> r((InstallResult*)l);
                    a.result = *r;
                    a.have_result = true;
                    if (a.args.launcher) {
                        ActEnded(a);
                    } else if (a.result.cancelled) {
                        a.notice = a.result.parts_kept_in.empty() ? "The install was cancelled; nothing of it was left in the folder."
                                   : "The download was cancelled; the parts fetched so far are kept in packs\\download, and the next run goes on from there.";
                        SetTarget(a, a.target);
                        Go(a, Page::Options);
                    } else {
                        Go(a, Page::Done);
                    }
                }
                ShutdownBlockReasonDestroy(h);
                // (closed while a removal ran: the window stays where it has something to say, a file the player has to delete or
                // why not all of it went; not where Windows shuts down)
                if (w == 1 && !a.shutdown && (a.uresult.code != kExitOk || !a.uresult.stays.empty())) a.close_after = false;
                if (a.close_after && IsWindow(h)) DestroyWindow(h);
                return 0;
            }
        }
        return DefWindowProcW(h, m, w, l);
    }
};

// ---- Offscreen pictures ------------------------------------------------------------------------------------------

struct Shot {
    Res& res;
    // Draws `a` at `scale` (1 = 96 dpi, 2 = 192 dpi) into a new WIC bitmap; settle: every animation at its target.
    IWICBitmap* Render(App& a, float scale, bool settle, double step = 0) {
        IWICBitmap* bmp = nullptr;
        if (FAILED(res.wic->CreateBitmap((UINT)(kW * scale + 0.5f), (UINT)(kH * scale + 0.5f), GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp))) return nullptr;
        D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.f * scale, 96.f * scale);
        ID2D1RenderTarget* rt = nullptr;
        if (FAILED(res.d2d->CreateWicBitmapRenderTarget(bmp, p, &rt))) { bmp->Release(); return nullptr; }
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        TargetRes tr;
        tr.Make(rt, a.args.launcher ? res.photo : nullptr);
        a.dt = settle ? 1000.0 : step;
        rt->BeginDraw();
        DrawApp(rt, tr, res, a, true);
        HRESULT hr = rt->EndDraw();
        tr.Release();
        rt->Release();
        if (FAILED(hr)) { bmp->Release(); return nullptr; }
        return bmp;
    }
    bool Save(IWICBitmapSource* src, const std::wstring& file) {
        IWICStream* st = nullptr;
        IWICBitmapEncoder* enc = nullptr;
        IWICBitmapFrameEncode* fr = nullptr;
        bool ok = SUCCEEDED(res.wic->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                  SUCCEEDED(res.wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                  SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fr, nullptr)) &&
                  SUCCEEDED(fr->Initialize(nullptr));
        UINT w = 0, h = 0;
        if (ok) src->GetSize(&w, &h);
        WICPixelFormatGUID f = GUID_WICPixelFormat32bppBGRA;
        ok = ok && SUCCEEDED(fr->SetSize(w, h)) && SUCCEEDED(fr->SetPixelFormat(&f)) && SUCCEEDED(fr->WriteSource(src, nullptr)) &&
             SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit());
        if (fr) fr->Release();
        if (enc) enc->Release();
        if (st) st->Release();
        return ok;
    }
};

// A made-up but realistic state for each picture.
App ShotApp(const std::string& state) {
    App a;
    a.shot = true;
    a.now = 12.5;
    a.scanned = true;
    a.payload.present = true;
    a.payload.date = "2026-11-28";
    a.payload.commit = "3b9aaf9b";
    a.payload.count = 1991;
    a.payload.bytes = 226000000ull;
    a.faf.faf = L"C:\\ProgramData\\FAForever";
    a.faf.game = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Supreme Commander Forged Alliance";
    a.faf.faf_ok = a.faf.fapath_ok = a.faf.game_ok = a.faf.nx2_ok = true;
    a.faf.nx2_count = 23;
    a.faf_time = 0;
    // The packs as the list gives them (made-up, realistic): listed, downloaded from the release unless said otherwise.
    auto pack = [](const char* name, const char* title, const char* kind, uint64_t bytes) {
        Choice c;
        c.name = name;
        c.title = Widen(title);
        c.kind = kind;
        c.listed = true;
        c.lp.name = name;
        c.lp.kind = kind;
        c.lp.bytes = bytes + bytes / 200;
        c.lp.installed_bytes = bytes;
        c.installed_bytes = bytes;
        c.download_bytes = c.lp.bytes;
        return c;
    };
    Choice m = pack("Maps SETONS_R", "Seton's Clutch, remastered", "maps", 1207000000ull),
           u = pack("Units UEF and Cybran", "Units: UEF and Cybran", "units", 338000000ull),
           f = pack("FAF units", "FAF's own units", "units-faf", 177000000ull);
    a.choices = {m, u, f};
    a.on = {true, true, true};
    a.list_state = 1;
    a.list_from = L"github.com";
    a.list.brief = "no connection?";
    a.chosen = a.choices;
    a.target = L"C:\\Users\\Player\\AppData\\Local\\Programs\\FA Remastered";
    a.free_bytes = 227000000000ull;
    a.args.settings = L"C:\\Users\\Player\\AppData\\Local\\FA Remastered";
    a.log_path = L"C:\\Users\\Player\\AppData\\Local\\Temp\\FARemasteredSetup.log";
    a.trans_t0 = -100;
    a.page = Page::Welcome;
    if (state == "welcome_unfolded") a.unfolded = true;
    if (state == "checks_pass") a.page = Page::Checks;
    if (state == "checks_plain" || state == "checks_plain_missing") {
        a.page = Page::Checks;
        a.args.ask.files = Files::Plain;
        a.faf.plain = true;
        if (state == "checks_plain_missing") a.faf.game_ok = false, a.faf.game.clear();
    }
    if (state == "checks_faf_missing") {
        a.page = Page::Checks;
        a.faf.faf_ok = a.faf.fapath_ok = a.faf.game_ok = a.faf.nx2_ok = false;
        a.faf.nx2_count = 0;
        a.faf.game.clear();
    }
    if (state == "options_two_packs") a.page = Page::Options;
    if (state == "options_no_space") {
        a.page = Page::Options;
        a.target = L"D:\\Games\\FA Remastered";
        a.free_bytes = 1350000000ull;
    }
    if (state == "options_reading_list" || state == "options_skipped") {
        // (the list not read yet, or not waited for: only what lies beside the setup is known)
        a.page = Page::Options;
        a.list_skipped = state == "options_skipped";
        a.list_state = a.list_skipped ? 3 : 0;
        a.choices.clear();
        a.on.clear();
    }
    if (state == "options_list_failed") {
        // (the list could not be read: a pack beside the setup still installs, named and ticked by the player)
        a.page = Page::Options;
        a.list_state = 2;
        Choice b;
        b.name = "Maps SETONS_R";
        b.title = L"Maps SETONS_R";
        b.kind = "maps";
        b.beside = true;
        b.disk.ok = true;
        b.disk.name = b.name;
        b.disk.kind = "maps";
        b.disk.bytes = b.installed_bytes = 1207000000ull;
        a.choices = {b};
        a.on = {true};
    }
    if (state == "options_from_list" || state == "options_six_packs" || state == "options_six_packs_scrolled") {
        // (every state a pack can be in: installed already, an update, needed by another, optional, on disk beside the
        // setup, not from the list, refused)
        a.page = Page::Options;
        if (state != "options_from_list")
            a.target = L"D:\\Games\\Supreme Commander\\Remasters and other things I keep around\\FA Remastered builds\\November\\FA Remastered";
        a.choices[0].beside = a.choices[0].beside_matches = true;
        a.choices[0].download_bytes = 0;
        a.choices[1].state = Choice::Update;
        a.choices[2].state = Choice::Installed;
        Choice s = pack("Units Aeon and Seraphim", "Units: Aeon and Seraphim", "units", 402000000ull);
        Choice shared = pack("Units shared", "Shared unit parts", "units", 41000000ull);
        s.needs = {"Units shared"};
        Choice o = pack("Maps extra", "Extra maps", "maps", 650000000ull);
        o.optional = true;
        Choice x;
        x.name = "Mod units BlackOps";
        x.title = L"Mod units BlackOps";
        x.kind = "units-mods";
        x.beside = true;
        x.disk.ok = true;
        x.disk.name = x.name;
        x.installed_bytes = x.disk.bytes = 96000000ull;
        Choice bad;
        bad.name = "maps-old.fapack";
        bad.beside = true;
        bad.disk.file = "maps-old.fapack";
        bad.disk.problem = "Its entries are not the ones pack-files.json lists.";
        a.choices.insert(a.choices.end(), {s, shared, o, x, bad});
        a.on = {true, true, false, true, false, false, false, false};
        if (state == "options_six_packs_scrolled") a.pack_scroll = 1e6f;  // (clamped to the list's end when drawn)
    }
    if (state == "options_download_cancelled") {
        a.page = Page::Options;
        a.notice = "The download was cancelled; the parts fetched so far are kept in packs\\download, and the next run goes on from there.";
        a.choices[0].download_bytes = 760000000ull;  // (what is still to fetch after the parts already here)
    }
    if (state == "installing_40") {
        a.page = Page::Installing;
        a.fake_progress = true;
        a.fake_total = a.payload.bytes + m.installed_bytes + u.installed_bytes + f.installed_bytes;
        a.fake_done = a.fake_total * 2 / 5;
        a.fake_item = "maps/SETONS_R/SETONS_R.scmap";
        a.fake_phase = 1;
        a.fake_source = 0;
        a.fake_dl_state = 3;
    }
    if (state == "installing_downloading" || state == "installing_checking") {
        a.page = Page::Installing;
        a.fake_progress = true;
        a.fake_phase = 0;
        a.fake_dl_state = state == "installing_checking" ? 2 : 1;
        a.fake_dl_index = 1;
        a.fake_dl_total = m.lp.bytes + u.lp.bytes + f.lp.bytes;
        a.fake_dl_done = m.lp.bytes + u.lp.bytes * 9 / 20;
        a.fake_dl_pack_total = u.lp.bytes;
        a.fake_dl_pack_done = u.lp.bytes * 9 / 20;
        a.fake_item = "units-uef-cybran.fapack.001";
    }
    if (state == "done" || state == "failed" || state == "done_downloaded" || state == "failed_part") {
        a.page = Page::Done;
        a.have_result = true;
        if (state == "done" || state == "done_downloaded") {
            a.result.payload_files = a.payload.count;
            a.result.payload_bytes = a.payload.bytes;
            a.result.shortcuts = {L"C:\\Users\\Player\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\FA Remastered.lnk"};
            if (state == "done_downloaded") {
                a.result.fetched = {m.name, u.name, f.name};
                a.result.downloaded = m.lp.bytes + u.lp.bytes + f.lp.bytes;
                a.result.download_seconds = 41.6;
            }
        } else if (state == "failed") {
            a.result.code = kExitFailed;
            a.result.error = "A file in the pack maps-setons_r.fapack is damaged: maps/SETONS_R/SETONS_R.scmap: its sha256 is not the one pack-files.json lists.";
        } else {
            a.result.code = kExitPartFailed;
            a.result.error = "A download failed: the part units-uef-cybran.fapack.002 was wrong twice (its sha256 is not the list's): not installed; "
                             "its download removed. The parts fetched so far are kept in packs\\download and the next run goes on from there; nothing was "
                             "installed or changed.";
            a.result.fetched = {m.name};
            a.result.missing = {u.name, f.name};
        }
    }
    // "fapack 2": the real set's packs and sizes (docs/ui-answers.md, the table of 2026-11-28): the base packs as rows,
    // the hd packs under "Full textures", the 8k ground under "Ultra ground".
    if (state.rfind("options_textures", 0) == 0 || state == "options_add_full" || state == "installing_rebuilding" || state == "done_standard" ||
        state == "done_full" || state == "options_beside" || state == "options_missing" || state == "installing_add_full" || state == "installing_placing" || state == "done_beside") {
        auto pk = [&](const char* name, const char* title, const char* kind, uint64_t packed, uint64_t inst, const char* group, const char* base) {
            Choice c = pack(name, title, kind, inst);
            c.lp.bytes = c.download_bytes = packed;
            c.group = c.lp.group = group;
            c.base = c.lp.base = base;
            c.optional = *group != 0;
            if (*base) c.needs = {base};
            // (the real set's file counts)
            static const std::map<std::string, uint64_t> files = {{"maps-setons_r", 1334}, {"shared", 954}, {"units-uef", 2218}, {"units-cybran", 2192},
                                                                  {"units-faf", 149}, {"shared-hd", 112}, {"units-uef-hd", 675}, {"units-cybran-hd", 595},
                                                                  {"units-faf-hd", 71}, {"ground-ultra", 105}};
            c.lp.file_count = files.count(name) ? files.at(name) : 0;
            return c;
        };
        // (the titles and the one label as package.py packset writes them since 2026-12-04)
        a.choices = {pk("maps-setons_r", "Seton's Clutch, remastered", "maps", 656052292ull, 1207300000ull, "", ""),
                     pk("shared", "Ground and effects", "units", 698637293ull, 1155000000ull, "", ""),
                     pk("units-uef", "UEF units", "units", 1597532659ull, 2572200000ull, "", ""),
                     pk("units-cybran", "Cybran units", "units", 1460735628ull, 2375400000ull, "", ""),
                     pk("units-faf", "FAF's own units", "units-faf", 163589470ull, 256900000ull, "", ""),
                     pk("shared-hd", "Full textures: Ground and effects", "units", 1411461523ull, 1870700000ull, "hd", "shared"),
                     pk("units-uef-hd", "Full textures: UEF units", "units", 2368093306ull, 4081200000ull, "hd", "units-uef"),
                     pk("units-cybran-hd", "Full textures: Cybran units", "units", 1553181958ull, 2915100000ull, "hd", "units-cybran"),
                     pk("units-faf-hd", "Full textures: FAF's own units", "units-faf", 343460364ull, 574600000ull, "hd", "units-faf"),
                     pk("ground-ultra", "Ultra ground (8k)", "units", 6879298424ull, 9395300000ull, "ultra", "")};
        a.choices.back().needs = {"shared"};
        a.choices[1].label = "Shared";
        // Chris's first real install (2026-12-04): the set's files and its packs.json beside the setup, nothing downloaded.
        const bool beside = state == "options_beside" || state == "installing_add_full" || state == "installing_placing" || state == "done_beside";
        if (beside) {
            a.list_from = L"the file beside the setup";
            for (auto& c : a.choices) {
                c.beside = c.beside_matches = true;
                c.download_bytes = 0;
            }
        }
        a.on = {true, true, true, true, true, false, false, false, false, false};
        if (state == "options_missing") {  // (issue 38: no connection, and some of the files were not fetched)
            a.list.beside = true;
            a.list.online = "no connection?";
            for (auto& c : a.choices) {
                c.local_only = true;
                for (int k = 1; k <= 2; ++k) c.lp.parts.push_back({c.name + ".fapack.00" + std::to_string(k), "", "", c.lp.bytes / 2});
                const bool gone = c.name == "units-cybran" || c.group == "ultra" || c.name == "units-cybran-hd";
                c.part_here = {!gone, c.name != "units-faf" && !gone};
                c.beside_parts = {gone ? L"" : L"x", gone || c.name == "units-faf" ? L"" : L"x"};
                c.absent = !c.Missing().empty();
                if (!c.absent) c.download_bytes = 0;
            }
            a.on = DefaultOn(a.choices);
        }
        a.page = Page::Options;
        if (state == "options_textures_full") a.full_textures = a.ultra_ground = true;
        if (state == "options_add_full") {
            // (a second run on an install with Standard textures: the base packs installed, up to date)
            for (size_t i = 0; i < 5; ++i) {
                a.choices[i].state = Choice::Installed;
                a.choices[i].download_bytes = 0;
                if (i >= 1) a.choices[i].textures = "standard";
            }
            a.on.assign(a.choices.size(), false);
            a.tstate.exists = a.tstate.ours = true;
            a.tstate.empty = false;
            a.tstate.old_date = "2026-11-28";
            a.full_textures = true;
        }
        std::vector<int> nb = a.NeededBy();
        a.chosen.clear();
        for (size_t i = 0; i < a.choices.size(); ++i) if (a.Chosen(i, nb)) a.chosen.push_back(a.choices[i]);
        if (state == "installing_rebuilding") {
            // (Standard installed before; now the full textures: the hd packs downloaded, the second one rebuilding)
            a.full_textures = true;
            a.chosen = {a.choices[5], a.choices[6], a.choices[7], a.choices[8]};
            a.payload.present = false;
            a.page = Page::Installing;
            a.fake_progress = true;
            a.fake_phase = 1;
            a.fake_dl_state = 3;
            a.fake_source = 1;
            a.fake_rebuilding = true;
            a.fake_total = 1870700000ull + 4081200000ull + 2915100000ull + 574600000ull;
            a.fake_done = 1870700000ull + 4081200000ull * 2 / 5;
            a.fake_item = "units/UEL0001/export/moho64/textures/UEL0001_lab_albedo.dds";
        }
        if (state == "done_standard" || state == "done_full") {
            a.page = Page::Done;
            a.have_result = true;
            a.result.payload_files = a.payload.count;
            a.result.payload_bytes = a.payload.bytes;
            a.result.shortcuts = {L"C:\\Users\\Player\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\FA Remastered.lnk"};
            bool full = state == "done_full";
            if (full) a.full_textures = true;
            a.chosen.clear();
            for (size_t i = 0; i < a.choices.size(); ++i) if (a.Chosen(i, nb) || (full && a.choices[i].group == "hd")) a.chosen.push_back(a.choices[i]);
            for (auto& c : a.chosen) {
                InstallResult::PackDone p;
                p.name = c.name;
                p.kind = c.kind;
                p.group = c.group;
                p.textures = c.group == "hd" ? "full" : (c.name == "maps-setons_r" ? "" : full ? "full" : "standard");
                a.result.packs.push_back(p);
                a.result.fetched.push_back(c.name);
                a.result.downloaded += c.lp.bytes;
            }
            a.result.download_seconds = full ? 344.0 : 152.0;
        }
        if (state == "installing_add_full" || state == "installing_placing") {
            // (Chris's second run, 2026-12-04: Standard installed, "Add full textures" with the hd packs beside the setup:
            // the program unchanged and kept, the first hd pack rebuilding, the others waiting; then the commit)
            for (size_t i = 0; i < 5; ++i) {
                a.choices[i].state = Choice::Installed;
                if (i >= 1) a.choices[i].textures = "standard";
            }
            a.full_textures = true;
            a.chosen = {a.choices[5], a.choices[6], a.choices[7], a.choices[8]};
            a.page = Page::Installing;
            a.fake_progress = true;
            a.fake_dl_state = 3;
            a.fake_payload_kept = a.payload.count;
            a.fake_total = 1870700000ull + 4081200000ull + 2915100000ull + 574600000ull;
            if (state == "installing_add_full") {
                a.fake_phase = 1;
                a.fake_source = 0;
                a.fake_rebuilding = true;
                a.fake_done = 1870700000ull * 2 / 5;
                a.fake_item = "units/_terrain/export/moho64/env/remaster/setonsr_snow_drift/setonsr_snow_drift_arh_4k.dds";
            } else {
                a.fake_phase = 2;
                a.fake_done = a.fake_total;
                a.fake_placed = 912;
                a.fake_to_place = 1456;
                a.fake_item = "units/URL0101/export/moho64/textures/URL0101_lab_albedo.dds";
            }
        }
        if (state == "done_beside") {
            // (a Standard install from the packs beside the setup: nothing downloaded; the list from its top, scrollable)
            a.page = Page::Done;
            a.have_result = true;
            a.result.payload_files = a.payload.count;
            a.result.payload_bytes = a.payload.bytes;
            a.result.shortcuts = {L"C:\\Users\\Player\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\FA Remastered.lnk"};
            a.chosen = {a.choices[0], a.choices[1], a.choices[2], a.choices[3], a.choices[4]};
            for (auto& c : a.chosen) {
                InstallResult::PackDone p;
                p.name = c.name;
                p.kind = c.kind;
                p.textures = c.name == "maps-setons_r" ? "" : "standard";
                a.result.packs.push_back(p);
                a.result.beside.push_back(c.name);
            }
            a.result.download_seconds = 4;
        }
    }
    if (state.rfind("launcher", 0) == 0) {
        a.args.launcher = true;
        a.page = Page::Home;
        a.here.date = "2027-01-01";
        a.here.commit = "3b9aaf9b";
        a.has_kept = true;
        a.kept.date = "2026-12-28";
        a.news = {{"2027-01-01", {"The first release.", "Sound that fits the place: shots and explosions echo off the hills around them, long in a valley and short on open land, and what sounds under water is dull."}},
                  {"2026-12-20", {"Big groups set off together in new games: a thousand units ordered to move are all on their way after about four seconds instead of twelve.", "The lobby's Mods button and Launch Game answer a little quicker."}}};
        a.choices[1].state = a.choices[0].state = Choice::Installed;
        a.choices[0].download_bytes = 0;
        Choice full = pack("Units hd", "Full textures: UEF and Cybran", "units", 13200000000ull), ultra = pack("ground-ultra", "Ultra ground (8k)", "units", 2100000000ull);
        full.group = "hd", full.base = "Units UEF and Cybran", ultra.group = "ultra";
        a.choices[1].textures = "standard";
        a.choices.push_back(full);
        a.choices.push_back(ultra);
        a.list.ok = a.list.core.ok = true;
        if (state == "launcher_looking") a.list_state = 0;
        if (state == "launcher_no_net") a.list_state = 2;
        if (state == "launcher_new_version" || state == "launcher_news" || state == "launcher_updating") {
            a.offer.program = true;
            a.offer.parts = {"FAF units"};
            a.offer.download = 84000000ull;
            a.list.core.ok = true;
            a.list.core.date = "2027-01-09";
            a.list.core.news = {{"2027-01-09", {"Fixed: on some cards with 4 GB of memory the picture could stand still for a second when a big battle began.",
                                                "The strategic icons can be made larger: Options > Interface > Icon Size.", "Saved games of the first release open as before."}}};
            for (auto& n : a.news) a.list.core.news.push_back(n);
        }
        if (state == "launcher_newer_parts") a.offer.parts = {"FAF units"}, a.offer.download = 177000000ull;
        if (state == "launcher_new_part") {
            Choice first = pack("maps-setons_r1", "Seton's Clutch, the first version", "maps", 170000000ull);
            first.state = Choice::New, first.download_bytes = 43000000ull;
            a.choices.push_back(first);
            a.offer.fresh = {first.name}, a.offer.fresh_download = first.download_bytes;
        }
        if (state == "launcher_no_faf") {
            a.faf.faf_ok = false;
            a.faf.problem = "FAF was not found in C:\\ProgramData\\FAForever (no bin\\init_faf.lua there).";
            a.args.ask.files = Files::Faf;
        }
        if (state == "launcher_said") a.said = "Updated to the version of 9 January 2027.";
        if (state == "launcher_starting") a.game = (HANDLE)1;
        if (state.rfind("launcher_parts", 0) == 0) a.page = Page::Parts;
        if (state == "launcher_parts") {  // (one that brings others along: the longest line of these rows)
            Choice maps = pack("maps-setons_new", "Seton's Clutch, new terrain (20 km and 40 km)", "maps", 96000000ull);
            Choice ground = pack("ground-setons_new", "Ground of the new Seton's", "units", 11400000000ull);
            ground.label = ground.lp.label = "Shared";
            maps.needs = maps.lp.needs = {"ground-setons_new"};
            a.choices.push_back(maps);
            a.choices.push_back(ground);
        }
        if (state == "launcher_parts_no_list") {
            a.list_state = 2;
            a.choices.resize(2);
            a.sure = kIdPartDo;
        }
        if (state == "launcher_news") a.page = Page::News;
        if (state.rfind("launcher_help", 0) == 0) a.page = Page::Help;
        if (state == "launcher_help_damaged") a.damage_known = true, a.damage.program = {"FA Remastered.exe", "data/lua/whatsnew.lua"}, a.damage.files = 11204;
        if (state == "launcher_help_fine") a.damage_known = true, a.damage.files = 11204, a.damage.bytes = 29400000000ull, a.has_kept = false;
        if (state == "launcher_help_back") a.sure = kIdGoBack, a.back_takes = L"The game's own maps, remastered";
        if (state == "launcher_updating") {
            a.page = Page::Installing;
            a.job = L"Updating FA Remastered";
            a.job_sub = L"to the version of 9 January 2027; the one before is kept";
            a.fake_progress = a.core_run = true;
            a.payload.bytes = 84000000ull;
            a.chosen = {a.choices[2]};
            a.fake_dl_state = 1;
            a.fake_dl_index = -2;
            a.fake_dl_done = a.fake_dl_pack_done = 31000000ull;
            a.fake_dl_total = 261000000ull;
            a.fake_dl_pack_total = 84000000ull;
            a.fake_phase = 0;
            a.fake_item = "FA Remastered";
        }
        if (state == "launcher_checking") {
            a.page = Page::Installing;
            a.job = L"Checking the files";
            a.job_sub = L"nothing is changed";
            a.fake_progress = a.checking = true;
            a.payload = Payload{};
            a.chosen.clear();
            a.fake_done = 11800000000ull;
            a.fake_total = 29400000000ull;
            a.fake_item = "units/UEL0401/UEL0401_Albedo.dds";
        }
        if (state == "launcher_failed") {
            a.page = Page::Done;
            a.result.code = kExitFailed;
            a.result.error = "FA Remastered is running from this folder (FA Remastered.exe): close it and try again. Nothing was changed.";
        }
    }
    if (state == "uninstall_done") {
        a.args.uninstall = true;
        a.page = Page::Done;
        a.uninstall_done = true;
        a.uresult.removed = 8850;
        a.uresult.stays = L"uninstall.exe";
        a.target = L"C:\\Users\\Player\\AppData\\Local\\Programs\\FA Remastered";
    }
    if (state == "uninstall_confirm" || state == "uninstall_no_install" || state == "uninstall_left") {
        a.args.uninstall = true;
        a.page = Page::Uninstall;
        a.tstate.exists = true;
        a.tstate.ours = state == "uninstall_confirm";
        a.in_install = state != "uninstall_no_install";
        a.tstate.empty = state == "uninstall_left";
        a.tstate.empty = false;
        if (!a.tstate.ours) a.target = L"C:\\Users\\Player\\Downloads";
    }
    return a;
}

}  // namespace

// ---- Entry points ------------------------------------------------------------------------------------------------

int RunGui(const GuiArgs& args) {
    Log("timing: gui start %.1f ms after the process started", MsSinceProcessStart());
    auto w = std::make_unique<Window>();
    App& a = w->app;
    a.args = args;
    if (a.args.ask.faf.empty()) a.args.ask.faf = DefaultFafFolder();
    if (a.args.settings.empty()) a.args.settings = DefaultSettingsFolder();
    a.log_path = LogPath();
    a.target = FullPath(args.dir.empty() ? DefaultInstallFolder() : args.dir);
    // (the window class names the install, so that the launcher of another one is another window)
    const std::wstring launcher_class = L"FARemasteredLauncher" + std::to_wstring(std::hash<std::wstring>{}(Lower(a.target)));
    if (args.launcher) {
        if (!MayHoldInstall(a.target)) {
            Log("launcher: no install in %s", Narrow(a.target).c_str());
            MessageBoxW(nullptr, (L"There is no install of FA Remastered in " + a.target + L". The launcher works from the folder it was installed into.").c_str(),
                        L"FA Remastered", MB_OK | MB_ICONINFORMATION);
            return kExitTargetRefused;
        }
        // One launcher of an install at a time: a second start brings the first to the front.
        if (HWND other = FindWindowW(launcher_class.c_str(), nullptr)) {
            if (IsIconic(other)) ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
            return kExitOk;
        }
        a.said = Printable(Narrow(args.said), 200);
        a.look_on = LooksForUpdates(a.args.settings);
    }
    if (!w->res.Init(args.launcher)) { Log("Direct2D or DirectWrite could not start"); return kExitFailed; }
    Log("timing: Direct2D and DirectWrite ready %.1f ms after the process started", MsSinceProcessStart());

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = Window::Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = args.launcher ? launcher_class.c_str() : L"FARemasteredSetup";
    RegisterClassExW(&wc);
    // The window opens on the monitor under the pointer, at that monitor's scale.
    POINT cur;
    GetCursorPos(&cur);
    HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTOPRIMARY);
    UINT dx = 96, dy = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dx, &dy);
    const RECT area = WorkArea(mon);
    w->dpi = dx = FitDpi(dx, area);
    if (args.launcher) w->res.LoadPhoto(Join(a.target, L"films"), MulDiv((int)kH, dx, 96));
    int ww = MulDiv((int)kW, dx, 96), wh = MulDiv((int)kH, dx, 96);
    int x = area.left + (area.right - area.left - ww) / 2, y = area.top + (area.bottom - area.top - wh) / 2;
    HWND h = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, args.uninstall ? L"FA Remastered - Uninstall" : args.launcher ? L"FA Remastered" : L"FA Remastered Setup",
                             WS_POPUP | WS_THICKFRAME | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, x, y, ww, wh, nullptr, nullptr, wc.hInstance, w.get());
    if (!h) { Log("the window could not be made (error %lu)", GetLastError()); return kExitFailed; }
    w->dpi = FitDpi(GetDpiForWindow(h), area);
    Log("window: %d x %d, scale %u of the monitor's %u", ww, wh, w->dpi, GetDpiForWindow(h));
    // Rounded corners, a dark frame, the system's shadow; cloaked until the first frame is drawn so that no empty
    // window ever shows.
    DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
    DwmSetWindowAttribute(h, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof corner);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    MARGINS mg{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(h, &mg);
    BOOL cloak = TRUE;
    DwmSetWindowAttribute(h, DWMWA_CLOAK, &cloak, sizeof cloak);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    Log("timing: window made %.1f ms after the process started", MsSinceProcessStart());

    if (args.uninstall) {
        a.page = Page::Uninstall;
        a.tstate = LookAtTarget(a.target);
        a.tstate.ours = MayHoldInstall(a.target);
        a.in_install = Lower(FullPath(Parent(ExePath()))) == Lower(FullPath(a.target));
    } else if (args.launcher) {
        StartLook(a);
        a.page = Page::Home;
    } else {
        // The scan runs beside the first frames: the Welcome page shows at once and fills in its build line.
        HWND hh = h;
        std::wstring exe = ExePath();
        FilesAsk faf = a.args.ask;
        a.scan_thread = std::thread([hh, exe, faf] {
            auto* s = new ScanResult;
            try {
                ReadPayload(exe, s->payload);
                s->faf = CheckFiles(faf);
                s->packs = FindPacks(Parent(exe));
            } catch (...) {
                // (a file too large or too broken to read: the window says the setup is damaged instead of vanishing)
                s->payload.problem = "a file beside the setup could not be read (see the log)";
                Log("scan FAILED: an exception while reading the setup and the packs beside it");
            }
            if (!PostMessageW(hh, WM_APP_SCANNED, 0, (LPARAM)s)) delete s;
        });
        a.page = Page::Welcome;
    }
    a.prev = Page::None;
    a.now = Now();
    a.trans_t0 = a.now;
    ShowWindow(h, SW_SHOW);
    w->Frame();
    cloak = FALSE;
    DwmSetWindowAttribute(h, DWMWA_CLOAK, &cloak, sizeof cloak);
    Log("timing: window shown %.1f ms after the process started", MsSinceProcessStart());

    MSG msg;
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                // Every thread of the window ends before it does (a list read is stopped; the others are short).
                *a.list_cancel = true;
                AbortNet(a.list_cancel.get());
                for (std::thread* t : {&a.worker, &a.scan_thread, &a.faf_thread, &a.list_thread})
                    if (t->joinable()) t->join();
                // (answers they posted after the window went are freed: none is left in the queue)
                MSG late;
                while (PeekMessageW(&late, nullptr, WM_APP, 0xBFFF, PM_REMOVE)) {
                    if (late.message == WM_APP_LIST) delete (ListResult*)late.lParam;
                    else if (late.message == WM_APP_FAF) delete (FafCheck*)late.lParam;
                    else if (late.message == WM_APP_SCANNED) delete (ScanResult*)late.lParam;
                }
                if (a.game) CloseHandle(a.game);
                return (int)msg.wParam;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (IsIconic(h) && a.game) {  // (minimised after Play: it still goes with the game's window)
            a.now = Now();
            WatchGame(a);
            Sleep(100);
            continue;
        }
        if (IsIconic(h)) { WaitMessage(); w->last = 0; continue; }
        const double f0 = Now();
        w->Frame();
        // (about 60 pictures a second are enough, also on a screen that shows 240; input is answered at once)
        if (const double rest = 1.0 / 62 - (Now() - f0); rest > 0.001)
            MsgWaitForMultipleObjects(0, nullptr, FALSE, (DWORD)(rest * 1000), QS_ALLINPUT);
        // The present normally waits for the screen's next refresh. When it does not (a covered window, or a driver
        // that presents at once), wait for the compositor instead, or for input when nothing of the window shows,
        // so the loop never spins the processor.
        if (w->rt && (w->rt->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED))
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 100, QS_ALLINPUT);
        else if (Now() - f0 < 0.002)
            DwmFlush();
    }
}

int RunShots(const std::wstring& folder, const std::wstring& films) {
    const double t_start = MsSinceProcessStart();
    CreateDirectoryW(folder.c_str(), nullptr);
    Res res;
    if (!res.Init(true)) { Log("shot: Direct2D, DirectWrite or WIC could not start"); return kExitShotFailed; }
    Log("timing: factories ready %.1f ms after the process started (shot mode started at %.1f ms)", MsSinceProcessStart(), t_start);
    if (!films.empty()) res.LoadPhoto(films, 1080);
    Shot s{res};
    // The first frame the program can show: the Welcome page, drawn offscreen at the user's scale (150 %).
    {
        App a = ShotApp("welcome");
        IWICBitmap* bmp = nullptr;
        if (SUCCEEDED(res.wic->CreateBitmap(1440, 900, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp))) {
            D2D1_RENDER_TARGET_PROPERTIES p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 144.f, 144.f);
            ID2D1RenderTarget* rt = nullptr;
            if (SUCCEEDED(res.d2d->CreateWicBitmapRenderTarget(bmp, p, &rt))) {
                TargetRes tr;
                tr.Make(rt);
                a.dt = 0;
                rt->BeginDraw();
                DrawApp(rt, tr, res, a, true);
                rt->EndDraw();
                tr.Release();
                rt->Release();
                Log("timing: first frame drawn offscreen (1440x900, the Welcome page) %.1f ms after the process started", MsSinceProcessStart());
            }
            bmp->Release();
        }
    }
    static const char* states[] = {"welcome", "welcome_unfolded", "checks_pass", "checks_faf_missing", "checks_plain", "checks_plain_missing", "options_two_packs",
                                   "options_no_space", "options_six_packs", "options_six_packs_scrolled", "options_reading_list", "options_skipped",
                                   "options_list_failed", "options_from_list", "options_download_cancelled", "installing_40",
                                   "installing_downloading", "installing_checking", "done", "done_downloaded", "failed", "failed_part",
                                   "uninstall_confirm", "uninstall_no_install", "uninstall_left", "options_textures_standard", "options_textures_full",
                                   "options_add_full", "installing_rebuilding", "done_standard", "done_full", "options_beside", "options_missing",
                                   "installing_add_full", "installing_placing", "done_beside", "uninstall_done",
                                   "launcher_home", "launcher_looking", "launcher_new_version", "launcher_newer_parts", "launcher_new_part", "launcher_no_net", "launcher_no_faf",
                                   "launcher_said", "launcher_starting", "launcher_parts", "launcher_parts_no_list", "launcher_news", "launcher_help", "launcher_help_damaged",
                                   "launcher_help_fine", "launcher_help_back", "launcher_updating", "launcher_checking", "launcher_failed"};
    int bad = 0;
    for (const char* st : states) {
        for (int scale = 1; scale <= 2; ++scale) {
            App a = ShotApp(st);
            // Two passes: the first sets every animation's target, the second draws them settled.
            IWICBitmap* b0 = s.Render(a, scale, true);
            if (b0) b0->Release();
            IWICBitmap* b = s.Render(a, scale, true);
            std::wstring file = Join(folder, Widen(st) + (scale == 1 ? L"_960.png" : L"_1920.png"));
            if (!b || !s.Save(b, file)) { ++bad; Log("shot FAILED: %s", Narrow(file).c_str()); }
            else Log("shot: %s", Narrow(file).c_str());
            if (b) b->Release();
        }
    }
    // The scales between: 150 %, and what 200 % becomes on a screen of 1920 x 1080 (984 high without its taskbar).
    const UINT fit = FitDpi(192, RECT{0, 0, 1920, 984});
    Log("fit: 1920 x 984 at 200 %%: scale %u; 3840 x 2064 at 200 %%: %u; 1366 x 728 at 125 %%: %u", fit, FitDpi(192, RECT{0, 0, 3840, 2064}), FitDpi(120, RECT{0, 0, 1366, 728}));
    for (const char* st : {"options_textures_full", "options_skipped", "launcher_new_version"})
        for (const UINT dpi : {144u, fit}) {
            App a = ShotApp(st);
            if (IWICBitmap* b0 = s.Render(a, dpi / 96.f, true)) b0->Release();
            IWICBitmap* b = s.Render(a, dpi / 96.f, true);
            const std::wstring file = Join(folder, Widen(st) + L"_scale" + std::to_wstring(dpi) + L".png");
            if (!b || !s.Save(b, file)) { ++bad; Log("shot FAILED: %s", Narrow(file).c_str()); }
            else Log("shot: %s", Narrow(file).c_str());
            if (b) b->Release();
        }
    // A page change: six frames over its 200 ms, side by side in one picture.
    auto strip = [&](const char* name, const char* state, Page from, Page to) {
        const int frames = 6, W = (int)kW, H = (int)kH;
        std::vector<uint8_t> px_all((size_t)W * frames * H * 4);
        bool ok = true;
        App a = ShotApp(state);
        a.prev = from;
        a.page = to;
        a.trans_t0 = 12.5;
        a.faf_time = 12.5;
        for (int f = 0; f < frames && ok; ++f) {
            a.now = 12.5 + 0.2 * f / (frames - 1);
            // The first frame: the old page as it stood, settled; then frames 40 ms apart, as the window would draw them.
            IWICBitmap* b = s.Render(a, 1, f == 0, 0.2 / (frames - 1));
            if (!b) { ok = false; break; }
            WICRect r{0, 0, W, H};
            IWICBitmapLock* lk = nullptr;
            if (SUCCEEDED(b->Lock(&r, WICBitmapLockRead, &lk))) {
                UINT stride = 0, size = 0;
                BYTE* px = nullptr;
                lk->GetStride(&stride);
                lk->GetDataPointer(&size, &px);
                for (int y = 0; y < H; ++y) memcpy(&px_all[((size_t)y * W * frames + (size_t)f * W) * 4], px + (size_t)y * stride, (size_t)W * 4);
                lk->Release();
            } else {
                ok = false;
            }
            b->Release();
        }
        IWICBitmap* big = nullptr;
        std::wstring file = Join(folder, Widen(name));
        if (ok && SUCCEEDED(res.wic->CreateBitmapFromMemory(W * frames, H, GUID_WICPixelFormat32bppPBGRA, W * frames * 4, (UINT)px_all.size(), px_all.data(), &big))) {
            if (!s.Save(big, file)) { ++bad; Log("shot FAILED: %s", Narrow(file).c_str()); }
            else Log("shot: %s", Narrow(file).c_str());
            big->Release();
        } else {
            ++bad;
            Log("shot FAILED: %s", Narrow(file).c_str());
        }
    };
    strip("transition_welcome_to_checks_strip.png", "checks_pass", Page::Welcome, Page::Checks);
    strip("transition_options_to_installing_strip.png", "installing_40", Page::Options, Page::Installing);
    Log("shots done: %d failed, %.1f ms after the process started", bad, MsSinceProcessStart());
    return bad ? kExitShotFailed : kExitOk;
}

}  // namespace fas
