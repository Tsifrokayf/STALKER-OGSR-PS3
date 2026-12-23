/* Native PlayStation 3 DualShock 3 / Sixaxis driver behind xr_nx_pad.h.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 *
 * Control mapping (native DualShock 3 FPS ergonomics):
 *   Left Stick        -> Movement (WASD)
 *   Right Stick       -> Camera Look / Menu Cursor
 *   R2                -> Fire / UI Click (XRPAD_ZR)
 *   L2                -> Aim / Right Click (XRPAD_ZL)
 *   L1 / R1           -> Lean Left / Lean Right (XRPAD_L / XRPAD_R)
 *   L3                -> Sprint Toggle (XRPAD_LSTICK)
 *   R3 / Circle (O)   -> Crouch / Deep Crouch (XRPAD_RSTICK)
 *   Cross (X)         -> Jump / Confirm (XRPAD_B)
 *   Square ([])       -> Reload / Hold = Ammo (XRPAD_Y)
 *   Triangle (/\)     -> Use / Talk (XRPAD_A)
 *   L1 + Triangle     -> Weapon Wheel (XRPAD_X)
 *   D-Pad             -> Quick Slots F1..F4
 *   Start             -> Pause / Esc (Hold = Quicksave)
 *   Select            -> Inventory / Hold = PDA
 */
#include <stdio.h>
#include <string.h>
#include <io/pad.h>
#include <io/mouse.h>
#include <sysutil/sysutil.h>

#include "../nx/xr_nx_pad.h"

static int s_ps3_pad_inited = 0;
static int s_ps3_mouse_inited = 0;

typedef struct xr_ps3_mouse_state
{
    int32_t dx;
    int32_t dy;
    int32_t wheel;
    uint8_t buttons;
    uint8_t connected;
} xr_ps3_mouse_state;

static int16_t ps3_stick_to_s16(unsigned int raw, int flip)
{
    int v = ((int)(raw & 0xFFu) - 128) * 256;
    if (v > 32767) v = 32767;
    if (v < -32767) v = -32767;
    if (v > -3500 && v < 3500) v = 0;
    return (int16_t)(flip ? -v : v);
}

void xr_nx_pad_init(void)
{
    if (!s_ps3_pad_inited)
    {
        s_ps3_pad_inited = 1;
        ioPadInit(7);
    }
    if (!s_ps3_mouse_inited)
    {
        s_ps3_mouse_inited = 1;
        ioMouseInit(2);
    }
}

void xr_ps3_mouse_poll(xr_ps3_mouse_state* out)
{
    static uint8_t s_last_buttons[4];

    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_ps3_mouse_inited)
        xr_nx_pad_init();

    mouseInfo minfo;
    memset(&minfo, 0, sizeof(minfo));
    if (ioMouseGetInfo(&minfo) != 0)
        return;

    const u32 maxPorts = minfo.max < 4u ? minfo.max : 4u;
    for (u32 port = 0; port < maxPorts; ++port)
    {
        if (minfo.status[port] == 0)
            continue;

        out->connected = 1;
        static int s_mouseLogConn = 0;
        if (!s_mouseLogConn)
        {
            s_mouseLogConn = 1;
            fprintf(stderr, "[ogsr/ps3] USB mouse connected on port %u (connected=%u)\n", (unsigned)port, (unsigned)minfo.connected);
            fflush(stderr);
        }

        mouseDataList dlist;
        memset(&dlist, 0, sizeof(dlist));
        if (ioMouseGetDataList(port, &dlist) == 0 && dlist.count > 0)
        {
            const u32 cnt = dlist.count <= MOUSE_MAX_DATA_LIST ? dlist.count : MOUSE_MAX_DATA_LIST;
            for (u32 k = 0; k < cnt; ++k)
            {
                if (dlist.list[k].update)
                {
                    out->dx    += (int32_t)dlist.list[k].x_axis;
                    out->dy    += (int32_t)dlist.list[k].y_axis;
                    out->wheel += (int32_t)dlist.list[k].wheel;
                    s_last_buttons[port] = dlist.list[k].buttons;
                }
            }
        }
        else
        {
            mouseData md;
            memset(&md, 0, sizeof(md));
            if (ioMouseGetData(port, &md) == 0 && md.update)
            {
                out->dx    += (int32_t)md.x_axis;
                out->dy    += (int32_t)md.y_axis;
                out->wheel += (int32_t)md.wheel;
                s_last_buttons[port] = md.buttons;
            }
        }

        out->buttons = s_last_buttons[port];
        break;
    }
}

void xr_nx_pad_poll(xr_nx_pad_state* out)
{
    static padData s_last_pad[MAX_PORT_NUM];
    static int     s_has_pad[MAX_PORT_NUM];

    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_ps3_pad_inited)
        xr_nx_pad_init();

    sysUtilCheckCallback();

    padInfo2 info;
    memset(&info, 0, sizeof(info));
    if (ioPadGetInfo2(&info) != 0)
        return;

    for (u32 port = 0; port < MAX_PORT_NUM; ++port)
    {
        if ((info.port_status[port] & 1u) == 0)
        {
            s_has_pad[port] = 0;
            continue;
        }
        padData raw;
        memset(&raw, 0, sizeof(raw));
        if (ioPadGetData(port, &raw) == 0 && raw.len > 0)
        {
            s_last_pad[port] = raw;
            s_has_pad[port] = 1;
        }
        if (!s_has_pad[port])
            continue;
        const padData* pad = &s_last_pad[port];

        out->pad_attached = 1;
        if (pad->BTN_R2)       out->buttons |= XRPAD_ZR;
        if (pad->BTN_L2)       out->buttons |= XRPAD_ZL;
        if (pad->BTN_L1)       out->buttons |= XRPAD_L;
        if (pad->BTN_R1)       out->buttons |= XRPAD_R;
        if (pad->BTN_L3)       out->buttons |= XRPAD_LSTICK;
        if (pad->BTN_R3)       out->buttons |= XRPAD_RSTICK;
        if (pad->BTN_CROSS)    out->buttons |= XRPAD_B;
        if (pad->BTN_CIRCLE)   out->buttons |= XRPAD_RSTICK;
        if (pad->BTN_SQUARE)   out->buttons |= XRPAD_Y;
        if (pad->BTN_TRIANGLE) out->buttons |= XRPAD_A;
        if (pad->BTN_START)    out->buttons |= XRPAD_PLUS;
        if (pad->BTN_SELECT)   out->buttons |= XRPAD_MINUS;
        if (pad->BTN_UP)       out->buttons |= XRPAD_DUP;
        if (pad->BTN_DOWN)     out->buttons |= XRPAD_DDOWN;
        if (pad->BTN_LEFT)     out->buttons |= XRPAD_DLEFT;
        if (pad->BTN_RIGHT)    out->buttons |= XRPAD_DRIGHT;

        if (pad->BTN_L1 && pad->BTN_TRIANGLE)
        {
            out->buttons &= ~XRPAD_A;
            out->buttons |= XRPAD_X;
        }

        out->lx = ps3_stick_to_s16(pad->ANA_L_H, 0);
        out->ly = ps3_stick_to_s16(pad->ANA_L_V, 1); /* +Y is up */
        out->rx = ps3_stick_to_s16(pad->ANA_R_H, 0);
        out->ry = ps3_stick_to_s16(pad->ANA_R_V, 1);
        break;
    }
}
