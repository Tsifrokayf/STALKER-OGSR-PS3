#include "StdAfx.h"
#include "ui_rml.h"

// ⭐14-10 (the owner: "touch controls like the mobile RE7 -- a minimum; a tap on the minimap opens the map, taps on the
// quick slots work"). The phone in play: a floating stick on the left part of the screen (it jumps under the thumb,
// pushed past its ring = sprint), a drag anywhere else on the right turns the camera, and a few round buttons --
// fire (a drag on it turns too), aim (a toggle), reload, crouch, use (only while something can be used, named by
// what it does to it), pause; and (the owner, the same evening) the weapon (a tap = the next one, held = the wheel)
// and the inventory.
//
// All of it is one virtual pad (g_touch_pad, xr_3da/IInputReceiver.h) that CInput::PollNxPad merges into the real
// pad's state on its next poll: the buttons land in the Switch's scheme (ZR fire, ZL aim, Y reload / held = the next
// ammo, R3 crouch / held = the deep one, A use, Plus pause, L3 sprint) with every rule it has, a pad plugged into the
// phone keeps working next to the screen, and the look goes in as mouse units, by what the finger moved.
//
// touch.rml only draws: the hit area of a button is its border box there, a little bigger, so the layout lives in one
// place (touch.rcss). The minimap's and the quick slots' boxes come from the HUD document (HudMapView, HudSlotRect).

// windowsx.h (the precompiled header) has these as macros over GetWindow(); Rml::Element declares methods so named
#undef GetNextSibling
#undef GetPreviousSibling
#undef GetPrevSibling
#undef GetFirstChild

#include <RmlUi/Core.h>
#include "xr_platform_keys.h"
#include "../xr_3da/IInputReceiver.h"
#include "../xr_3da/nx/xr_nx_pad.h"
#include "Level.h"
#include "Actor.h"
#include "xr_level_controller.h"
#include "ui/UIPdaAux.h"
#include "InventoryBox.h"
#include "UsableScriptObject.h"
#include "InventoryOwner.h"
#include "inventory_item.h"
#include "entity_alive.h"
#include "HUDManager.h"
#include "UI.h"
#include "UIGameSP.h"
#include "../xrCDB/ISpatial.h"
#include "ai_space.h"
#include "script_engine.h"

#ifdef XR_PLATFORM_MOBILE
int g_touch_controls = 1; // touch_controls (console_commands.cpp)
#else
int g_touch_controls = 0;
#endif
// The look (14-10 evening, the owner: "like CoD Mobile -- now it takes a lot of swiping to turn round or aim"): in
// degrees per INCH the finger moves (the panel's dpi), whatever mouse_sens says; a fast flick turns more (up to
// 1 + touch_look_accel times), aiming gets its own factor on top of the engine's own slowing by the zoom's FOV.
float g_touch_look = 100.f; // touch_look_deg
float g_touch_look_ads = 1.25f; // touch_look_ads
float g_touch_look_accel = 1.f; // touch_look_accel
int g_touch_stick_float = 0; // touch_stick_float: 0 = fixed anchored ring (default), 1 = floating follow

namespace
{
Rml::ElementDocument* s_doc = nullptr;
bool s_shown = false;
u32 s_next_try = 0;

struct Btn
{
    const char* id;
    u32 bit;
    bool toggle; // a tap flips it (aim), else held while the finger is
    bool look; // a drag on it turns the camera too (fire)
    Rml::Element* el;
};
Btn s_btns[] = {
    {"t-fire", XRPAD_ZR, false, true, nullptr},     {"t-aim", XRPAD_ZL, true, false, nullptr},
    {"t-reload", XRPAD_Y, false, false, nullptr},   {"t-crouch", XRPAD_RSTICK, false, false, nullptr},
    {"t-use", XRPAD_A, false, false, nullptr},      {"t-pause", XRPAD_PLUS, false, false, nullptr},
    // the pad's X: a tap = the next weapon, held = the wheel, which the drag on the button turns (UIRml::WheelMouse)
    {"t-weapon", XRPAD_X, false, true, nullptr},    {"t-inv", XRPAD_MINUS, false, false, nullptr},
    // Android additions: Jump (B -> Space)
    {"t-jump", XRPAD_B, false, false, nullptr},
};
constexpr int kUse = 4;
const char* s_use_kind = nullptr; // the t-use attribute its text is from now
u32 s_use_seen = 0; // when something to use was last in front: generous grace window for touch
u16 s_use_obj_id = u16(-1); // cached usable target ID so tapping #t-use still activates if crosshair drifted
Rml::Element* s_stick = nullptr;
Rml::Element* s_knob = nullptr;
Rml::Element* s_pda = nullptr;
Rml::Element* s_torch = nullptr;

// Interactive on-screen HUD layout editor state + persistence ($app_data_root$/touch_layout.ltx)
struct LayoutItem
{
    const char* id;
    const char* label; // UTF-8 Russian display name in editor toolbar
    float base_w;      // base CSS width (dp), 0 = auto (pill)
    float base_h;      // base CSS height (dp)
    float base_r;      // base border-radius (dp)
    bool  is_stick;
    bool  customized = false;
    float cx = 0.5f;   // normalized center [0..1]
    float cy = 0.5f;
    float scale = 1.f; // 0.60 .. 1.60
    Rml::Element* el = nullptr;
};
LayoutItem s_layout[] = {
    {"t-stick",  "Стик движения", 168.f, 168.f, 84.f, true},
    {"t-fire",   "Огонь",         112.f, 112.f, 56.f, false},
    {"t-aim",    "Прицел",         76.f,  76.f, 38.f, false},
    {"t-crouch", "Присед",         76.f,  76.f, 38.f, false},
    {"t-jump",   "Прыжок",         76.f,  76.f, 38.f, false},
    {"t-reload", "Перезарядка",    76.f,  76.f, 38.f, false},
    {"t-weapon", "Оружие",         76.f,  76.f, 38.f, false},
    {"t-use",    "Взаимодействие",  0.f,  64.f, 32.f, false},
    {"t-torch",  "Фонарь",         64.f,  48.f, 10.f, false},
    {"t-pda",    "КПК / Карта",    58.f,  48.f, 10.f, false},
    {"t-inv",    "Инвентарь",      58.f,  48.f, 10.f, false},
    {"t-pause",  "Пауза",          48.f,  48.f, 10.f, false},
};
float s_layout_opacity = 1.0f;
bool  s_layout_loaded = false;
Rml::Vector2i s_layout_dims{0, 0};

bool  s_edit_mode = false;
int   s_edit_sel = 1; // default highlight: Fire button
bool  s_edit_dragging = false;
bool  s_edit_touch_down = false;
u32   s_edit_touch_id = 0;
Rml::Vector2f s_edit_drag_off{0.f, 0.f};
Rml::Element* s_te_info = nullptr;
Rml::Element* s_te_sdec = nullptr;
Rml::Element* s_te_sinc = nullptr;
Rml::Element* s_te_odec = nullptr;
Rml::Element* s_te_oinc = nullptr;
Rml::Element* s_te_reset = nullptr;
Rml::Element* s_te_done = nullptr;

// Live input source tracking (Touch vs Gamepad vs Keyboard)
bool s_kb_mode = false;

// The way out of a screen (touch_close.rml): shown over any screen that takes input, a tap on it is the pad's Plus
// (Esc over a screen, xr_3da/xr_input_sdl.cpp) for a few frames.
Rml::ElementDocument* s_close = nullptr;
bool s_close_shown = false;
u32 s_close_try = 0;
int s_close_frames = 0; // Plus held this many frames more
struct CloseListener final : public Rml::EventListener
{
    void ProcessEvent(Rml::Event& ev) override
    {
        if (ev.GetId() == Rml::EventId::Click)
            s_close_frames = 3;
    }
} s_close_listener;

enum class Role
{
    Stick,
    Look,
    Button,
    Map,
    Torch,
    Slot,
};
struct Finger
{
    u32 id;
    Role role;
    int idx; // the button, the quick slot
    Rml::Vector2f start, last;
    u32 t0;
};
xr_vector<Finger> s_fingers;
bool s_aim = false; // the aim toggle
Rml::Vector2f s_anchor; // the stick's centre while a finger holds it
bool s_run = false; // pushed past the ring: sprint was sent, again only after it came back in

Rml::String px(float v) { return Rml::String(std::to_string(int(v + 0.5f)) + "px"); }
Rml::String dp_str(float v)
{
    char buf[32];
    xr_sprintf(buf, sizeof(buf), "%.1fdp", v);
    return Rml::String(buf);
}

void layout_path(string_path& out)
{
    FS.update_path(out, "$app_data_root$", "touch_layout.ltx");
}

void load_layout_file()
{
    if (s_layout_loaded)
        return;
    s_layout_loaded = true;
    string_path fn;
    layout_path(fn);
    if (!FS.exist(fn))
        return;
    CInifile ini(fn, TRUE, TRUE, FALSE);
    CInifile* pIni = &ini;
    if (pIni->section_exist("global"))
    {
        s_layout_opacity = std::clamp(READ_IF_EXISTS(pIni, r_float, "global", "opacity", 1.f), 0.30f, 1.0f);
    }
    for (LayoutItem& it : s_layout)
    {
        if (!pIni->section_exist(it.id))
            continue;
        it.customized = READ_IF_EXISTS(pIni, r_u32, it.id, "custom", 0u) != 0;
        it.cx = std::clamp(READ_IF_EXISTS(pIni, r_float, it.id, "cx", 0.5f), 0.03f, 0.97f);
        it.cy = std::clamp(READ_IF_EXISTS(pIni, r_float, it.id, "cy", 0.5f), 0.03f, 0.97f);
        it.scale = std::clamp(READ_IF_EXISTS(pIni, r_float, it.id, "scale", 1.f), 0.60f, 1.60f);
    }
    Msg("~ [touch] loaded custom layout from '%s' (opacity %.2f)", fn, s_layout_opacity);
}

void save_layout_file()
{
    string_path fn;
    layout_path(fn);
    CInifile ini(fn, FALSE, FALSE, TRUE);
    ini.w_float("global", "opacity", s_layout_opacity);
    for (const LayoutItem& it : s_layout)
    {
        if (!it.customized && std::fabs(it.scale - 1.f) < 0.005f)
            continue;
        ini.w_u32(it.id, "custom", it.customized ? 1u : 0u);
        ini.w_float(it.id, "cx", it.cx);
        ini.w_float(it.id, "cy", it.cy);
        ini.w_float(it.id, "scale", it.scale);
    }
    Msg("~ [touch] saved custom layout to '%s'", fn);
}

void apply_layout_item(LayoutItem& it, const Rml::Vector2i& dims)
{
    if (!it.el)
        return;
    char opBuf[24];
    xr_sprintf(opBuf, sizeof(opBuf), "%.2f", s_layout_opacity);
    it.el->SetProperty("opacity", opBuf);

    const float sc = it.scale;
    const bool scaled = std::fabs(sc - 1.f) >= 0.005f;
    if (scaled)
    {
        if (it.base_w > 0.f)
            it.el->SetProperty("width", dp_str(it.base_w * sc));
        else
            it.el->SetProperty("min-width", dp_str(162.f * sc));
        it.el->SetProperty("height", dp_str(it.base_h * sc));
        if (!it.is_stick)
            it.el->SetProperty("line-height", dp_str((it.base_h - 4.f) * sc));
        it.el->SetProperty("border-radius", dp_str(it.base_r * sc));
        if (it.is_stick && s_knob)
        {
            const float kw = 72.f * sc;
            const float ko = (it.base_w * sc - kw) * 0.5f;
            s_knob->SetProperty("width", dp_str(kw));
            s_knob->SetProperty("height", dp_str(kw));
            s_knob->SetProperty("border-radius", dp_str(kw * 0.5f));
            s_knob->SetProperty("left", dp_str(ko));
            s_knob->SetProperty("top", dp_str(ko));
        }
    }
    else
    {
        it.el->RemoveProperty("width");
        it.el->RemoveProperty("min-width");
        it.el->RemoveProperty("height");
        it.el->RemoveProperty("line-height");
        it.el->RemoveProperty("border-radius");
        if (it.is_stick && s_knob)
        {
            s_knob->RemoveProperty("width");
            s_knob->RemoveProperty("height");
            s_knob->RemoveProperty("border-radius");
            s_knob->RemoveProperty("left");
            s_knob->RemoveProperty("top");
        }
    }

    if (it.customized && dims.x > 0 && dims.y > 0)
    {
        const float dpRatio = (s_doc && s_doc->GetContext()) ? s_doc->GetContext()->GetDensityIndependentPixelRatio() : 1.f;
        Rml::Vector2f sz = it.el->GetBox().GetSize(Rml::BoxArea::Border);
        if (sz.x < 4.f || sz.y < 4.f)
        {
            const float wdp = (it.base_w > 0.f ? it.base_w : 162.f) * sc;
            sz.x = wdp * dpRatio;
            sz.y = it.base_h * sc * dpRatio;
        }
        const float lx = std::clamp(it.cx * float(dims.x) - sz.x * 0.5f, 0.f, std::max(0.f, float(dims.x) - sz.x));
        const float ty = std::clamp(it.cy * float(dims.y) - sz.y * 0.5f, 0.f, std::max(0.f, float(dims.y) - sz.y));
        it.el->SetProperty("left", px(lx));
        it.el->SetProperty("top", px(ty));
        it.el->SetProperty("right", "auto");
        it.el->SetProperty("bottom", "auto");
    }
    else
    {
        it.el->RemoveProperty("left");
        it.el->RemoveProperty("top");
        it.el->RemoveProperty("right");
        it.el->RemoveProperty("bottom");
    }
}

void apply_all_layout(const Rml::Vector2i& dims)
{
    for (LayoutItem& it : s_layout)
        apply_layout_item(it, dims);
    s_layout_dims = dims;
}

void update_editor_info()
{
    if (!s_te_info)
        return;
    const int n = int(std::size(s_layout));
    if (s_edit_sel >= 0 && s_edit_sel < n)
    {
        const LayoutItem& it = s_layout[s_edit_sel];
        char buf[160];
        xr_sprintf(buf, sizeof(buf), "%s  |  Размер: %d%%  |  Прозрачность: %d%%",
                   it.label, int(it.scale * 100.f + 0.5f), int(s_layout_opacity * 100.f + 0.5f));
        s_te_info->SetInnerRML(buf);
    }
    for (int i = 0; i < n; ++i)
        if (s_layout[i].el)
            s_layout[i].el->SetClass("edit-sel", s_edit_mode && i == s_edit_sel);
}

bool build()
{
    s_doc = UIRmlInternal::BuildDocument("touch.rml");
    if (!s_doc)
    {
        s_next_try = Device.dwFrame + 600;
        return false;
    }
    for (Btn& b : s_btns)
        b.el = s_doc->GetElementById(b.id);
    s_stick = s_doc->GetElementById("t-stick");
    s_knob = s_doc->GetElementById("t-knob");
    s_pda = s_doc->GetElementById("t-pda");
    s_torch = s_doc->GetElementById("t-torch");
    for (LayoutItem& it : s_layout)
        it.el = s_doc->GetElementById(it.id);
    s_te_info  = s_doc->GetElementById("te-info");
    s_te_sdec  = s_doc->GetElementById("te-sdec");
    s_te_sinc  = s_doc->GetElementById("te-sinc");
    s_te_odec  = s_doc->GetElementById("te-odec");
    s_te_oinc  = s_doc->GetElementById("te-oinc");
    s_te_reset = s_doc->GetElementById("te-reset");
    s_te_done  = s_doc->GetElementById("te-done");
    load_layout_file();
    s_layout_dims = Rml::Vector2i(0, 0);
    s_doc->Hide();
    s_shown = false;
    Msg("~ [touch] controls built (dpi %.0f)", g_display_dpi);
    return true;
}

bool inside(Rml::Element* e, const Rml::Vector2f& p, float grow)
{
    if (!e || !e->IsVisible(true))
        return false;
    const Rml::Vector2f pos = e->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f size = e->GetBox().GetSize(Rml::BoxArea::Border);
    const float gx = size.x * grow, gy = size.y * grow;
    return p.x >= pos.x - gx && p.x <= pos.x + size.x + gx && p.y >= pos.y - gy && p.y <= pos.y + size.y + gy;
}

// What A does to the thing in front, as the t-use attribute to take the text from; nullptr = nothing to use.
// Checks exact crosshair hit first, then a tight (~15 deg) line-of-sight cone fallback so
// traders behind desks (Sidorovich) and recessed bunker doors catch reliably without ever
// triggering when looking away or through walls.
const char* use_kind(CActor* a, u16& out_id)
{
    out_id = u16(-1);
    if (!a || HUD().GetUI()->MainInputReceiver())
        return nullptr;

    if (CGameObject* o = a->ObjectWeLookingAt())
    {
        if (smart_cast<IInventoryBox*>(o))
        {
            out_id = o->ID();
            return "data-open";
        }
        const char* act = a->GetDefaultActionForObject();
        if (act && act[0])
        {
            out_id = o->ID();
            if (CInventoryOwner* io = smart_cast<CInventoryOwner*>(o))
            {
                CEntityAlive* ea = smart_cast<CEntityAlive*>(o);
                if (ea && ea->g_Alive())
                    return "data-talk";
                if (ea && !ea->g_Alive())
                    return "data-search";
            }
            if (smart_cast<CInventoryItem*>(o))
                return "data-take";
            if (!xr_strcmp(act, "character_use"))
                return "data-talk";
            if (!xr_strcmp(act, "dead_character_use") || !xr_strcmp(act, "dead_character_use_or_drag"))
                return "data-search";
            if (!xr_strcmp(act, "car_character_use"))
                return "data-drive";
            if (!xr_strcmp(act, "inventory_item_use") || !xr_strcmp(act, "inventory_item_use_or_drag"))
                return "data-take";
            if (!xr_strcmp(act, "game_object_drag"))
                return "data-drag";
            return "data-use"; // a script object's own tip (doors, switches, ...)
        }
    }

    // Tight forward cone + static line-of-sight assist for touch:
    // reaches Sidorovich across his counter (~2.8m) and recessed doors (~2.3m) ONLY when
    // genuinely looking directly at them (within ~14-16 deg) with no wall in between.
    if (!g_SpatialSpace)
        return nullptr;
    const Fvector& eye = Device.vCameraPosition;
    const Fvector& fwd = Device.vCameraDirection;
    Fvector queryCenter;
    queryCenter.mad(eye, fwd, 1.3f);

    static xr_vector<ISpatial*> s_near;
    s_near.clear();
    g_SpatialSpace->q_sphere(s_near, 0, STYPE_COLLIDEABLE, queryCenter, 2.9f);

    CGameObject* bestObj = nullptr;
    const char* bestKind = nullptr;
    float bestScore = -1.f;

    for (ISpatial* sp : s_near)
    {
        CObject* obj = sp ? sp->dcast_CObject() : nullptr;
        if (!obj || obj == a || !obj->getVisible() || obj->getDestroy())
            continue;
        CGameObject* go = smart_cast<CGameObject*>(obj);
        if (!go)
            continue;

        const char* kind = nullptr;
        float maxDist = 2.2f;
        float minDot = 0.965f; // ~15 deg half-angle

        CUsableScriptObject* uo = smart_cast<CUsableScriptObject*>(go);
        CInventoryOwner* io = smart_cast<CInventoryOwner*>(go);
        CEntityAlive* ea = smart_cast<CEntityAlive*>(go);
        IInventoryBox* box = smart_cast<IInventoryBox*>(go);

        if (io && ea && ea->g_Alive() && io->IsTalkEnabled())
        {
            kind = "data-talk";
            maxDist = 2.85f; // reaches Sidorovich across his wooden desk
            minDot = 0.965f; // ~15 deg — must actually be looking at the NPC
        }
        else if (uo && uo->tip_text() && uo->tip_text()[0])
        {
            kind = "data-use";
            maxDist = 2.35f; // recessed bunker/house doors
            minDot = 0.955f; // ~17 deg
        }
        else if (box && box->IsOpened())
        {
            kind = "data-open";
            maxDist = 2.15f;
            minDot = 0.965f;
        }
        if (!kind)
            continue;

        // Aim at upper chest for live NPCs so looking at their face/chest matches cleanly.
        Fvector targetPt;
        go->Center(targetPt);
        if (io && ea && ea->g_Alive())
            targetPt.y += 0.35f;

        Fvector toT;
        toT.sub(targetPt, eye);
        const float dist = toT.magnitude();
        if (dist < 0.1f || dist > maxDist)
            continue;
        Fvector dirT = toT;
        dirT.div(dist);
        const float dp = dirT.dotproduct(fwd);
        if (dp < minDot)
            continue;

        // Static wall occlusion check: never offer Talk/Use through a closed wall or ceiling.
        collide::rq_result rq{};
        if (g_pGameLevel->ObjectSpace.RayPick(eye, dirT, dist - 0.15f, collide::rqtStatic, rq, a))
            continue;

        const float score = dp * 3.0f - (dist / maxDist) * 0.5f;
        if (score > bestScore)
        {
            bestScore = score;
            bestObj = go;
            bestKind = kind;
        }
    }

    if (bestObj && bestKind)
    {
        out_id = bestObj->ID();
        return bestKind;
    }
    return nullptr;
}

// Fallback dispatch when the user taps #t-use while the crosshair ray just slipped off
// the target (during the grace window or cone assist): directly activates the cached object.
void dispatch_cached_use(CActor* a)
{
    if (!a || s_use_obj_id == u16(-1) || HUD().GetUI()->MainInputReceiver())
        return;
    if (a->ObjectWeLookingAt())
        return; // regular XRPAD_A -> ActorUse() will handle the live crosshair target cleanly
    CGameObject* go = smart_cast<CGameObject*>(Level().Objects.net_Find(s_use_obj_id));
    if (!go || go->getDestroy() || !go->getVisible())
        return;
    Fvector c;
    go->Center(c);
    if (c.distance_to(Device.vCameraPosition) > 3.5f)
        return;

    if (CUsableScriptObject* uo = smart_cast<CUsableScriptObject*>(go))
    {
        uo->use(a);
        if (HUD().GetUI()->MainInputReceiver())
            return;
    }
    if (IInventoryBox* box = smart_cast<IInventoryBox*>(go))
    {
        if (box->object().nonscript_usable() && box->IsOpened())
        {
            if (CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()))
                pGameSP->StartCarBody(a, box);
            return;
        }
    }
    if (CInventoryOwner* io = smart_cast<CInventoryOwner*>(go))
    {
        CEntityAlive* ea = smart_cast<CEntityAlive*>(go);
        if (ea && ea->g_Alive())
        {
            if (!a->IsTalking())
                a->RunTalkDialog(io);
            return;
        }
        if (ea && !ea->g_Alive())
        {
            if (CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame()))
                pGameSP->StartCarBody(a, io);
            return;
        }
    }
}

bool inside01(const Frect& r, float x, float y) { return x >= r.x1 && x <= r.x2 && y >= r.y1 && y <= r.y2; }

float stick_radius() { return s_stick ? std::max(1.f, s_stick->GetBox().GetSize(Rml::BoxArea::Border).x * 0.5f) : 80.f; }

Rml::Vector2f stick_fixed_center(const Rml::Vector2i& dims)
{
    if (s_stick)
    {
        const Rml::Vector2f pos = s_stick->GetAbsoluteOffset(Rml::BoxArea::Border);
        const Rml::Vector2f size = s_stick->GetBox().GetSize(Rml::BoxArea::Border);
        if (size.x > 1.f && size.y > 1.f)
            return pos + size * 0.5f;
    }
    const float r = stick_radius();
    return Rml::Vector2f(r + 52.f, float(dims.y) - r - 38.f);
}

void knob_at(const Rml::Vector2f& off) // off: from the stick's centre, px
{
    if (!s_stick || !s_knob)
        return;
    const float r = stick_radius();
    const float k = s_knob->GetBox().GetSize(Rml::BoxArea::Border).x * 0.5f;
    s_knob->SetProperty("left", px(r + off.x - k));
    s_knob->SetProperty("top", px(r + off.y - k));
}

void stick_place(bool held)
{
    if (!s_stick)
        return;
    s_stick->SetClass("active", held);
    if (held && g_touch_stick_float)
    {
        const float r = stick_radius();
        s_stick->SetProperty("left", px(s_anchor.x - r));
        s_stick->SetProperty("top", px(s_anchor.y - r));
        s_stick->SetProperty("right", "auto");
        s_stick->SetProperty("bottom", "auto");
        return;
    }
    // Restore either the user's custom anchored layout or CSS default.
    if (s_layout[0].customized && s_doc && s_doc->GetContext())
    {
        apply_layout_item(s_layout[0], s_doc->GetContext()->GetDimensions());
    }
    else
    {
        s_stick->RemoveProperty("left");
        s_stick->RemoveProperty("top");
        s_stick->RemoveProperty("right");
        s_stick->RemoveProperty("bottom");
    }
    if (!held && s_knob)
    {
        if (std::fabs(s_layout[0].scale - 1.f) >= 0.005f)
        {
            const float kw = 72.f * s_layout[0].scale;
            const float ko = (s_layout[0].base_w * s_layout[0].scale - kw) * 0.5f;
            s_knob->SetProperty("left", dp_str(ko));
            s_knob->SetProperty("top", dp_str(ko));
        }
        else
        {
            s_knob->RemoveProperty("left");
            s_knob->RemoveProperty("top");
        }
    }
}

void open_map()
{
    // the map key's own way (the 3D PDA, the "no PDA" rules), the 2D map screen where it has no binding
    const int dik = get_action_dik(kMAP);
    if (dik > 0 && g_pGameLevel)
    {
        Level().IR_OnKeyboardPress(dik);
        Level().IR_OnKeyboardRelease(dik);
        return;
    }
    UIRml::PdaOpen(eptMap);
}

void toggle_torch()
{
    int dik = get_action_dik(kTORCH);
    if (dik <= 0)
        dik = DIK_L;
    if (g_pGameLevel)
    {
        Level().IR_OnKeyboardPress(dik);
        Level().IR_OnKeyboardRelease(dik);
    }
}

void use_slot(int n)
{
    luabind::functor<void> f;
    if (!ai().script_engine().functor("ogsr_quick_slots.use_slot", f))
    {
        static bool s_said = false;
        if (!s_said)
            Msg("! [touch] ogsr_quick_slots.use_slot does not exist: a tap on a quick slot does nothing");
        s_said = true;
        return;
    }
    f(n);
}

void release(const Finger& f, const Rml::Vector2i& dims)
{
    const Rml::Vector2f d = f.last - f.start;
    const float tapR = 0.04f * float(dims.y);
    const bool tap = d.x * d.x + d.y * d.y < tapR * tapR && Device.dwTimeContinual - f.t0 < 600;
    if (f.role == Role::Stick)
    {
        s_run = false;
        stick_place(false);
    }
    else if (f.role == Role::Map && tap)
        open_map();
    else if (f.role == Role::Torch && tap)
        toggle_torch();
    else if (f.role == Role::Slot && tap)
        use_slot(f.idx);
}

void drop_all(const Rml::Vector2i& dims)
{
    for (const Finger& f : s_fingers)
        if (f.role == Role::Stick)
            release(f, dims); // the stick only: nothing is tapped on the way out of play
    s_fingers.clear();
    s_aim = false;
    s_run = false;
    stick_place(false);
    for (Btn& b : s_btns)
        if (b.el)
            b.el->SetClass("held", false);
    if (s_pda)
        s_pda->SetClass("held", false);
    if (s_torch)
        s_torch->SetClass("held", false);
}

Role pick(const Rml::Vector2f& p, const Rml::Vector2i& dims, int& idx)
{
    for (int i = 0; i < int(std::size(s_btns)); ++i)
        if (inside(s_btns[i].el, p, i == kUse ? 0.30f : 0.15f))
        {
            idx = i;
            return Role::Button;
        }
    if (inside(s_pda, p, 0.15f))
        return Role::Map;
    if (inside(s_torch, p, 0.15f))
        return Role::Torch;
    const float x01 = p.x / float(dims.x), y01 = p.y / float(dims.y);
    Frect r;
    if (UIRml::HudMapView(r) && inside01(r, x01, y01))
        return Role::Map;
    for (int n = 1; n <= 4; ++n)
        if (UIRml::HudSlotRect(n, r) && inside01(r, x01, y01))
        {
            idx = n;
            return Role::Slot;
        }
    const bool stickFree = std::none_of(s_fingers.begin(), s_fingers.end(), [](const Finger& f) { return f.role == Role::Stick; });
    if (stickFree)
    {
        if (g_touch_stick_float)
        {
            if (p.x < 0.45f * float(dims.x))
                return Role::Stick;
        }
        else if (inside(s_stick, p, 0.75f) || (p.x < 0.36f * float(dims.x) && p.y > 0.45f * float(dims.y)))
            return Role::Stick;
    }
    return Role::Look;
}

// The px a finger moved this frame -> the mouse units CActor::IR_OnMouseMove turns by: inches (the panel's dpi) times
// touch_look_deg, the speed's gain, the aim's factor, over what one unit turns (mouse_sens).
void look_units(float px_x, float px_y, float& ux, float& uy)
{
    static float s_speed = 0.f; // in/s, smoothed over a few frames: one jumpy sample must not kick the gain
    const float dpi = g_display_dpi > 0.f ? g_display_dpi : 400.f;
    const float in_x = px_x / dpi, in_y = px_y / dpi;
    const float dt = std::max(Device.fTimeDeltaReal, 0.001f);
    const float v = std::sqrt(in_x * in_x + in_y * in_y) / dt;
    s_speed += (v - s_speed) * 0.5f;
    // the gain: 1 below 2 in/s (aiming), rising smoothly to 1 + accel at 10 in/s (a flick)
    float t = std::clamp((s_speed - 2.f) / 8.f, 0.f, 1.f);
    t = t * t * (3.f - 2.f * t);
    float deg = g_touch_look * (1.f + g_touch_look_accel * t);
    if (s_aim)
        deg *= g_touch_look_ads;
    const float per_unit = std::max(psMouseSens * psMouseSensScale / 50.f, 1e-5f); // radians a mouse unit turns
    const float k = deg2rad(deg) / per_unit;
    ux = in_x * k;
    uy = in_y * k;
}

// A real pad plugged into the phone (14-10, the owner: "a pad connected -- the touch buttons hide"): the last one used
// wins. A button or a stick of the pad hides the controls on the screen (and the close button over the screens: the
// pad has its own way out), a finger landing on the screen or the pad going away brings them back.
bool s_pad_mode = false;
u32 s_pad_seen = 0; // g_pad_real_frame last looked at
u32 s_touch_prev = 0; // fingers on the screen the frame before

void pad_mode_frame()
{
    const xr_pad_touch_state& t = g_pad_touch;
    const u32 fingers = (t.frame && Device.dwFrame - t.frame <= 1) ? t.count : 0;
    if (!g_pad_attached)
        s_pad_mode = false;
    else if (g_pad_real_frame != s_pad_seen)
    {
        s_pad_mode = true;
        s_kb_mode = false;
    }
    else if (fingers > s_touch_prev)
    {
        s_pad_mode = false;
        s_kb_mode = false;
    }
    s_pad_seen = g_pad_real_frame;
    s_touch_prev = fingers;
}

void edit_mode_frame(const Rml::Vector2i& dims)
{
    if (!s_doc)
        return;
    s_doc->SetClass("editing", true);
    if (Rml::Element* use = s_btns[kUse].el)
        use->SetClass("off", false);

    // Zero virtual pad so gameplay never fires/moves/turns while arranging HUD buttons.
    g_touch_pad.frame = Device.dwFrame;
    g_touch_pad.buttons = 0;
    g_touch_pad.lx = g_touch_pad.ly = 0;

    const xr_pad_touch_state& t = g_pad_touch;
    const u32 n = (t.frame && Device.dwFrame - t.frame <= 1) ? t.count : 0;
    if (n == 0)
    {
        s_edit_touch_down = false;
        s_edit_dragging = false;
        update_editor_info();
        return;
    }

    const Rml::Vector2f p(t.x[0] * float(dims.x), t.y[0] * float(dims.y));
    const u32 tid = t.id[0];

    if (!s_edit_touch_down || tid != s_edit_touch_id)
    {
        s_edit_touch_down = true;
        s_edit_touch_id = tid;
        s_edit_dragging = false;

        // Check toolbar buttons first.
        auto adjust_scale = [&](float delta) {
            if (s_edit_sel >= 0 && s_edit_sel < int(std::size(s_layout)))
            {
                LayoutItem& it = s_layout[s_edit_sel];
                it.scale = std::clamp(it.scale + delta, 0.60f, 1.60f);
                apply_layout_item(it, dims);
            }
        };
        if (inside(s_te_sdec, p, 0.12f)) { adjust_scale(-0.10f); update_editor_info(); return; }
        if (inside(s_te_sinc, p, 0.12f)) { adjust_scale(+0.10f); update_editor_info(); return; }
        if (inside(s_te_odec, p, 0.12f)) { s_layout_opacity = std::clamp(s_layout_opacity - 0.10f, 0.30f, 1.0f); apply_all_layout(dims); update_editor_info(); return; }
        if (inside(s_te_oinc, p, 0.12f)) { s_layout_opacity = std::clamp(s_layout_opacity + 0.10f, 0.30f, 1.0f); apply_all_layout(dims); update_editor_info(); return; }
        if (inside(s_te_reset, p, 0.12f))
        {
            s_layout_opacity = 1.0f;
            for (LayoutItem& it : s_layout)
            {
                it.customized = false;
                it.scale = 1.0f;
            }
            apply_all_layout(dims);
            string_path fn;
            layout_path(fn);
            FS.file_delete(fn);
            if (s_te_info)
                s_te_info->SetInnerRML("Сброшено к стандартному расположению");
            return;
        }
        if (inside(s_te_done, p, 0.12f))
        {
            save_layout_file();
            s_edit_mode = false;
            s_edit_dragging = false;
            s_edit_touch_down = false;
            s_doc->SetClass("editing", false);
            for (LayoutItem& it : s_layout)
                if (it.el)
                    it.el->SetClass("edit-sel", false);
            return;
        }

        // Otherwise check if touching any editable control (iterate backwards so smaller/top controls win).
        for (int i = int(std::size(s_layout)) - 1; i >= 0; --i)
        {
            LayoutItem& it = s_layout[i];
            if (!it.el || !inside(it.el, p, 0.18f))
                continue;
            s_edit_sel = i;
            const Rml::Vector2f pos = it.el->GetAbsoluteOffset(Rml::BoxArea::Border);
            const Rml::Vector2f sz = it.el->GetBox().GetSize(Rml::BoxArea::Border);
            const Rml::Vector2f center = pos + sz * 0.5f;
            s_edit_drag_off = center - p;
            s_edit_dragging = true;
            update_editor_info();
            return;
        }
        update_editor_info();
        return;
    }

    if (s_edit_dragging && s_edit_sel >= 0 && s_edit_sel < int(std::size(s_layout)) && dims.x > 0 && dims.y > 0)
    {
        LayoutItem& it = s_layout[s_edit_sel];
        const Rml::Vector2f nc = p + s_edit_drag_off;
        it.cx = std::clamp(nc.x / float(dims.x), 0.03f, 0.97f);
        it.cy = std::clamp(nc.y / float(dims.y), 0.03f, 0.97f);
        it.customized = true;
        apply_layout_item(it, dims);
    }
    update_editor_info();
}

// The close button over the screens; true while it presses Plus (the play's controls stay out of the way then).
bool close_frame()
{
    const bool want = g_touch_controls && !s_pad_mode && UIRml::Ready() && UIRml::WantsInput() && !UIRml::MenuActive() && g_pad_play_frame != Device.dwFrame;
    if (!s_close && want && Device.dwFrame >= s_close_try)
    {
        s_close = UIRmlInternal::BuildDocument("touch_close.rml");
        if (s_close)
        {
            s_close->AddEventListener(Rml::EventId::Click, &s_close_listener);
            s_close->Hide();
            s_close_shown = false;
        }
        else
            s_close_try = Device.dwFrame + 600;
    }
    if (s_close)
    {
        if (want)
        {
            // a thumb's size whatever the screen's unit: 0.28 inch
            const float side = std::max(48.f, (g_display_dpi > 0.f ? g_display_dpi : 300.f) * 0.28f);
            s_close->SetProperty("width", px(side));
            s_close->SetProperty("height", px(side));
            s_close->SetProperty("line-height", px(side));
            s_close->SetProperty("border-radius", px(side * 0.5f));
            s_close->SetProperty("font-size", px(side * 0.62f));
            if (!s_close_shown)
            {
                s_close->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
                s_close_shown = true;
            }
            s_close->PullToFront();
        }
        else if (s_close_shown)
        {
            s_close->Hide();
            s_close_shown = false;
        }
    }
    if (s_close_frames <= 0)
        return false;
    --s_close_frames;
    g_touch_pad.frame = Device.dwFrame;
    g_touch_pad.buttons = XRPAD_PLUS;
    g_touch_pad.lx = g_touch_pad.ly = 0;
    return true;
}
} // namespace

void UIRmlInternal::TouchControlsFrame()
{
    pad_mode_frame();
    if (!s_edit_mode && close_frame())
        return;
    const bool active = s_edit_mode
        ? UIRml::Ready()
        : (g_touch_controls && !s_pad_mode && g_pad_play_frame == Device.dwFrame && UIRml::Ready());
    if (!s_doc)
    {
        if (!active || Device.dwFrame < s_next_try || !build())
            return;
    }
    Rml::Context* ctx = s_doc->GetContext();
    const Rml::Vector2i dims = ctx ? ctx->GetDimensions() : Rml::Vector2i(0, 0);
    if (!active || dims.x <= 0 || dims.y <= 0)
    {
        if (s_shown)
        {
            s_doc->SetClass("editing", false);
            s_doc->Hide();
            s_shown = false;
            drop_all(dims);
        }
        return;
    }
    if (!s_shown)
    {
        s_doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        s_shown = true;
    }
    s_doc->PullToFront();

    if (s_layout_dims != dims)
        apply_all_layout(dims);

    if (s_edit_mode)
    {
        edit_mode_frame(dims);
        return;
    }
    s_doc->SetClass("editing", false);

    // use: shown whenever looking at OR standing right in front of a usable NPC/door/box,
    // with a generous 950 ms grace window so moving the thumb onto #t-use never loses the target.
    if (Rml::Element* use = s_btns[kUse].el)
    {
        CActor* a = Actor();
        u16 objId = u16(-1);
        const char* kind = a ? use_kind(a, objId) : nullptr;
        const u32 now = Device.dwTimeContinual;
        if (kind)
        {
            s_use_seen = now;
            s_use_obj_id = objId;
            if (kind != s_use_kind)
            {
                s_use_kind = kind;
                use->SetInnerRML(use->GetAttribute<Rml::String>(kind, ""));
            }
        }
        // Keep the button briefly (450ms) so reaching with the thumb doesn't miss,
        // but cancel immediately if the player turns away from the cached target (>22 deg).
        bool stillFacing = true;
        if (!kind && s_use_obj_id != u16(-1))
        {
            CGameObject* go = smart_cast<CGameObject*>(Level().Objects.net_Find(s_use_obj_id));
            if (!go || go->getDestroy())
                stillFacing = false;
            else
            {
                Fvector tp;
                go->Center(tp);
                Fvector d;
                d.sub(tp, Device.vCameraPosition);
                const float dist = d.magnitude();
                if (dist > 3.2f || (dist > 0.1f && (d.dotproduct(Device.vCameraDirection) / dist) < 0.92f))
                    stillFacing = false;
            }
        }
        const bool held = std::any_of(s_fingers.begin(), s_fingers.end(), [](const Finger& f) { return f.role == Role::Button && f.idx == kUse; });
        const bool show = s_use_kind && ((stillFacing && now - s_use_seen < 450) || held);
        if (!show)
        {
            s_use_kind = nullptr;
            s_use_obj_id = u16(-1);
        }
        use->SetClass("off", !show);
    }

    // the fingers this frame
    const xr_pad_touch_state& t = g_pad_touch;
    const u32 n = (t.frame && Device.dwFrame - t.frame <= 1) ? std::min<u32>(t.count, 4) : 0;
    for (auto it = s_fingers.begin(); it != s_fingers.end();)
    {
        bool still = false;
        for (u32 i = 0; i < n && !still; ++i)
            still = t.id[i] == it->id;
        if (still)
            ++it;
        else
        {
            release(*it, dims);
            it = s_fingers.erase(it);
        }
    }

    u32 buttons = 0;
    s16 lx = 0, ly = 0;
    float look_x = 0.f, look_y = 0.f; // px the look fingers moved this frame
    for (u32 i = 0; i < n; ++i)
    {
        const Rml::Vector2f p(t.x[i] * float(dims.x), t.y[i] * float(dims.y));
        auto it = std::find_if(s_fingers.begin(), s_fingers.end(), [&](const Finger& f) { return f.id == t.id[i]; });
        if (it == s_fingers.end())
        {
            Finger f{t.id[i], Role::Look, 0, p, p, Device.dwTimeContinual};
            f.role = pick(p, dims, f.idx);
            if (f.role == Role::Button && s_btns[f.idx].toggle)
                s_aim = !s_aim;
            if (f.role == Role::Button && f.idx == kUse)
                dispatch_cached_use(Actor());
            if (f.role == Role::Stick)
            {
                const float r = stick_radius();
                if (g_touch_stick_float)
                    s_anchor = Rml::Vector2f(std::clamp(p.x, r, float(dims.x) - r), std::clamp(p.y, r, float(dims.y) - r));
                else
                    s_anchor = stick_fixed_center(dims);
                stick_place(true);
                if (!g_touch_stick_float)
                {
                    const Rml::Vector2f v = p - s_anchor;
                    const float len = std::sqrt(v.x * v.x + v.y * v.y);
                    const Rml::Vector2f dir = len > 0.5f ? v / len : Rml::Vector2f(0.f, 0.f);
                    const float m = std::min(len / r, 1.f);
                    lx = s16(dir.x * m * 32767.f);
                    ly = s16(-dir.y * m * 32767.f);
                    knob_at(dir * std::min(len, r));
                }
            }
            s_fingers.push_back(f);
            continue; // moves count from the next frame
        }
        Finger& f = *it;
        const Rml::Vector2f d = p - f.last;
        f.last = p;
        switch (f.role)
        {
        case Role::Look:
            look_x += d.x;
            look_y += d.y;
            break;
        case Role::Button:
            if (s_btns[f.idx].look)
            {
                look_x += d.x;
                look_y += d.y;
            }
            break;
        case Role::Stick: {
            const float r = stick_radius();
            if (!g_touch_stick_float)
                s_anchor = stick_fixed_center(dims);
            Rml::Vector2f v = p - s_anchor;
            float len = std::sqrt(v.x * v.x + v.y * v.y);
            if (g_touch_stick_float && len > 1.6f * r) // floating mode only: base follows a far thumb
            {
                s_anchor = s_anchor + v * ((len - 1.6f * r) / len);
                stick_place(true);
                v = p - s_anchor;
                len = 1.6f * r;
            }
            const Rml::Vector2f dir = len > 0.5f ? v / len : Rml::Vector2f(0.f, 0.f);
            const float m = std::min(len / r, 1.f);
            lx = s16(dir.x * m * 32767.f);
            ly = s16(-dir.y * m * 32767.f); // the pad's +y is up
            knob_at(dir * std::min(len, r));
            if (!s_run && len > 1.3f * r)
            {
                s_run = true;
                buttons |= XRPAD_LSTICK; // one frame: the sprint key tapped
            }
            else if (s_run && len < 0.9f * r)
                s_run = false;
            break;
        }
        default: break;
        }
    }

    for (Btn& b : s_btns)
        if (b.el)
            b.el->SetClass("held", false);
    if (s_pda)
        s_pda->SetClass("held", false);
    if (s_torch)
        s_torch->SetClass("held", false);
    for (const Finger& f : s_fingers)
    {
        if (f.role == Role::Button)
        {
            Btn& b = s_btns[f.idx];
            if (!b.toggle)
                buttons |= b.bit;
            if (b.el)
                b.el->SetClass("held", true);
        }
        else if (f.role == Role::Map && s_pda)
            s_pda->SetClass("held", true);
        else if (f.role == Role::Torch && s_torch)
            s_torch->SetClass("held", true);
    }
    if (s_aim)
        buttons |= XRPAD_ZL;
    if (s_btns[1].el)
        s_btns[1].el->SetClass("on", s_aim);

    g_touch_pad.frame = Device.dwFrame;
    g_touch_pad.buttons = buttons;
    g_touch_pad.lx = lx;
    g_touch_pad.ly = ly;
    float gx, gy;
    look_units(look_x, look_y, gx, gy);
    g_touch_pad.look_x += gx;
    g_touch_pad.look_y += gy;
}

void UIRmlInternal::TouchControlsHide()
{
    if (s_doc && s_shown)
    {
        Rml::Context* ctx = s_doc->GetContext();
        const Rml::Vector2i dims = ctx ? ctx->GetDimensions() : Rml::Vector2i(0, 0);
        s_doc->Hide();
        s_shown = false;
        drop_all(dims);
    }
    if (s_close && s_close_shown)
    {
        s_close->Hide();
        s_close_shown = false;
    }
}

void UIRmlInternal::TouchControlsShutdown()
{
    s_doc = nullptr; // released with the context
    s_shown = false;
    s_fingers.clear();
    s_aim = false;
    s_run = false;
    s_use_kind = nullptr; // the new document's t-use has its default text
    s_close = nullptr;
    s_close_shown = false;
    s_close_frames = 0;
    for (Btn& b : s_btns)
        b.el = nullptr;
    for (LayoutItem& it : s_layout)
        it.el = nullptr;
    s_te_info = s_te_sdec = s_te_sinc = s_te_odec = s_te_oinc = s_te_reset = s_te_done = nullptr;
    s_layout_dims = Rml::Vector2i(0, 0);
    s_edit_mode = false;
    s_edit_dragging = false;
    s_edit_touch_down = false;
    s_use_obj_id = u16(-1);
    s_stick = s_knob = s_pda = s_torch = nullptr;
}

UIRml::InputSource UIRml::ActiveInputSource()
{
    if (g_pad_attached && s_pad_mode)
        return InputSource::Gamepad;
    if (s_kb_mode && !g_touch_controls)
        return InputSource::Keyboard;
#ifdef XR_PLATFORM_MOBILE
    if (g_touch_controls && !s_kb_mode)
        return InputSource::Touch;
    if (g_pad_attached)
        return InputSource::Gamepad;
    return g_touch_controls ? InputSource::Touch : InputSource::Keyboard;
#elif defined(__SWITCH__) || defined(__vita__) || defined(__PS3__)
    return InputSource::Gamepad;
#else
    if (g_touch_controls && !s_kb_mode)
        return InputSource::Touch;
    return InputSource::Keyboard;
#endif
}

void UIRmlInternal::NotifyKeyboardInput()
{
    if (!g_pad_attached || !s_pad_mode)
        s_kb_mode = true;
}

void UIRmlInternal::NotifyTouchInput()
{
    s_pad_mode = false;
    s_kb_mode = false;
}

void UIRml::TouchLayoutEditorOpen()
{
    g_touch_controls = 1;
    s_pad_mode = false;
    s_kb_mode = false;
    s_edit_mode = true;
    s_edit_sel = 1;
    s_edit_dragging = false;
    s_edit_touch_down = false;
    Msg("~ [touch] HUD layout editor opened");
}

bool UIRml::TouchLayoutEditorActive()
{
    return s_edit_mode;
}
