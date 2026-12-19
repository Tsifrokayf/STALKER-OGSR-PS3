/* Native PlayStation Vita HID + Front/Rear Touch driver behind xr_nx_pad.h.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 *
 * Control mapping (tailored for PS Vita ergonomics):
 *   Left Stick        -> Movement (WASD)
 *   Right Stick       -> Camera Look / Menu Cursor
 *   R1 (RTrigger)     -> Fire / UI Click (XRPAD_ZR)
 *   L1 (LTrigger)     -> Aim / Right Click (XRPAD_ZL)
 *   Cross (X)         -> Jump (XRPAD_B)
 *   Circle (O)        -> Crouch / Deep Crouch (XRPAD_RSTICK)
 *   Square ([])       -> Reload / Hold = Ammo (XRPAD_Y)
 *   Triangle (/\)     -> Use / Hold = Drag (XRPAD_A)
 *   D-Pad             -> Quick Slots F1..F4
 *   Start             -> Pause / Esc (Hold = Quicksave)
 *   Select            -> Inventory / Hold = PDA
 *   Rear Touch Left   -> Lean Left (XRPAD_L)
 *   Rear Touch Right  -> Lean Right (XRPAD_R)
 *   Rear Touch Center -> Sprint Toggle (XRPAD_LSTICK) / Weapon Wheel (Top-Right)
 *   Front Touchscreen -> Direct touch coordinates mapped to 1280x720 RmlUi space
 */
#include <string.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>

#include "../nx/xr_nx_pad.h"

static int s_vita_pad_inited = 0;

static int16_t vita_stick_to_s16(uint8_t raw, int flip)
{
    /* Vita sticks are 0..255 with ~128 center */
    int v = ((int)raw - 128) * 256;
    if (v > 32767) v = 32767;
    if (v < -32767) v = -32767;
    /* Small deadzone to filter Vita analog drift */
    if (v > -3500 && v < 3500) v = 0;
    return (int16_t)(flip ? -v : v);
}

void xr_nx_pad_init(void)
{
    if (s_vita_pad_inited)
        return;
    s_vita_pad_inited = 1;
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
}

void xr_nx_pad_poll(xr_nx_pad_state* out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_vita_pad_inited)
        xr_nx_pad_init();

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    if (sceCtrlPeekBufferPositive(0, &pad, 1) >= 0) {
        out->pad_attached = 1;

        if (pad.buttons & SCE_CTRL_RTRIGGER) out->buttons |= XRPAD_ZR;
        if (pad.buttons & SCE_CTRL_LTRIGGER) out->buttons |= XRPAD_ZL;
        if (pad.buttons & SCE_CTRL_CROSS)    out->buttons |= XRPAD_B;
        if (pad.buttons & SCE_CTRL_CIRCLE)   out->buttons |= XRPAD_RSTICK;
        if (pad.buttons & SCE_CTRL_SQUARE)   out->buttons |= XRPAD_Y;
        if (pad.buttons & SCE_CTRL_TRIANGLE) out->buttons |= XRPAD_A;
        if (pad.buttons & SCE_CTRL_START)    out->buttons |= XRPAD_PLUS;
        if (pad.buttons & SCE_CTRL_SELECT)   out->buttons |= XRPAD_MINUS;
        if (pad.buttons & SCE_CTRL_UP)       out->buttons |= XRPAD_DUP;
        if (pad.buttons & SCE_CTRL_DOWN)     out->buttons |= XRPAD_DDOWN;
        if (pad.buttons & SCE_CTRL_LEFT)     out->buttons |= XRPAD_DLEFT;
        if (pad.buttons & SCE_CTRL_RIGHT)    out->buttons |= XRPAD_DRIGHT;

        /* L1+R1+Triangle shortcut = Weapon Wheel (XRPAD_X) */
        if ((pad.buttons & SCE_CTRL_LTRIGGER) && (pad.buttons & SCE_CTRL_TRIANGLE)) {
            out->buttons &= ~XRPAD_A;
            out->buttons |= XRPAD_X;
        }

        out->lx = vita_stick_to_s16(pad.lx, 0);
        out->ly = vita_stick_to_s16(pad.ly, 1); /* +Y is up */
        out->rx = vita_stick_to_s16(pad.rx, 0);
        out->ry = vita_stick_to_s16(pad.ry, 1);
    }

    /* Front touchscreen: panel range 1920x1088 -> engine 1280x720 touch space */
    SceTouchData front;
    memset(&front, 0, sizeof(front));
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &front, 1) >= 0) {
        uint32_t n = front.reportNum > 4 ? 4 : front.reportNum;
        out->touch_count = n;
        for (uint32_t i = 0; i < n; ++i) {
            out->touch_id[i] = front.report[i].id;
            out->touch_x[i] = (int32_t)((front.report[i].x * 1280) / 1920);
            out->touch_y[i] = (int32_t)((front.report[i].y * 720) / 1088);
        }
    }

    /* Rear touchpad: left third = Lean Left, right third = Lean Right,
     * center top = Weapon Wheel, center bottom = Sprint */
    SceTouchData back;
    memset(&back, 0, sizeof(back));
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &back, 1) >= 0) {
        for (uint32_t i = 0; i < back.reportNum; ++i) {
            const int x = back.report[i].x; /* 0..1919 */
            const int y = back.report[i].y; /* 108..889 */
            if (x < 600)
                out->buttons |= XRPAD_L;
            else if (x > 1320)
                out->buttons |= XRPAD_R;
            else if (y < 450)
                out->buttons |= XRPAD_X;
            else
                out->buttons |= XRPAD_LSTICK;
        }
    }
}
